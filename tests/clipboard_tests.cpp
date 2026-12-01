
#include "worker.h"
#include "diagnostics.h"
#include <fstream>
#include <iostream>
#include <cstring>
#include <thread>
#include <future>

using namespace cs;
namespace {
struct Unavailable {};
void expect(bool success, const char* why) {
    if (!success) throw std::runtime_error(why);
}
class IsolatedClipboard {
    HWINSTA original = GetProcessWindowStation();
    HDESK originalDesktop = GetThreadDesktop(GetCurrentThreadId());
    HWINSTA station{};
    HDESK desk{};
public:
    HWND window{};
    IsolatedClipboard() {
        // A separate desktop alone shares the user's clipboard. NULL asks Windows for a
        // per-logon station name and avoids the administrator requirement for custom names.
        station = CreateWindowStationW(nullptr,0,GENERIC_ALL,nullptr);
        if (!station) {
            if (GetLastError() == ERROR_ACCESS_DENIED) throw Unavailable{};
            fail(L"Create isolated window station");
        }
        wchar_t initial[256]{}, isolated[256]{};
        USEROBJECTFLAGS flags{};
        const bool privateStation=
            GetUserObjectInformationW(original,UOI_NAME,initial,sizeof initial,nullptr) &&
            GetUserObjectInformationW(station,UOI_NAME,isolated,sizeof isolated,nullptr) &&
            GetUserObjectInformationW(station,UOI_FLAGS,&flags,sizeof flags,nullptr) &&
            !(flags.dwFlags&WSF_VISIBLE) && _wcsicmp(initial,isolated)!=0 && _wcsicmp(L"WinSta0",isolated)!=0;
        if (!privateStation) {
            CloseWindowStation(station);
            throw Unavailable{};
        }
        if (!SetProcessWindowStation(station)) fail(L"Attach isolated window station");
        desk = CreateDesktopW(L"QA", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desk || !SetThreadDesktop(desk)) fail(L"Create isolated desktop");
        wchar_t actual[256]{};
        if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, actual, sizeof actual, nullptr) ||
            _wcsicmp(isolated,actual)!=0) throw Error(L"Refusing to change the interactive clipboard.");
        window = CreateWindowW(L"STATIC", L"Private test owner", WS_POPUP, 0, 0, 5, 5,
                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window) fail(L"Private clipboard window");
    }
    ~IsolatedClipboard() {
        if (window) DestroyWindow(window);
        SetThreadDesktop(originalDesktop);
        if (desk) CloseDesktop(desk);
        SetProcessWindowStation(original);
        if (station) CloseWindowStation(station);
    }
};

struct Open {
    explicit Open(HWND owner) {
        for (int attempt = 0; attempt < 20; ++attempt) {
            if (OpenClipboard(owner)) return;
            Sleep(20);
        }
        fail(L"Open private clipboard");
    }
    ~Open() { CloseClipboard(); }
};
void put(UINT format, const void* source, size_t size) {
    HGLOBAL value = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!value) throw std::bad_alloc();
    void* locked = GlobalLock(value);
    if (!locked) {
        GlobalFree(value);
        fail(L"Lock test data");
    }
    std::memcpy(locked, source, size);
    GlobalUnlock(value);
    if (!SetClipboardData(format, value)) {
        GlobalFree(value);
        fail(L"Write private clipboard");
    }
}
void putText(HWND owner, const std::wstring& text, int policy = -1) {
    Open clipboard(owner);
    expect(EmptyClipboard() != FALSE, "clear private clipboard");
    put(CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    if (policy == 0 || policy == 1) {
        DWORD flag = policy;
        put(RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"), &flag, sizeof flag);
    } else if (policy == 2) {
        DWORD flag = 1;
        put(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), &flag, sizeof flag);
    }
}
void bitmap(HWND owner) {
    Open clipboard(owner);
    expect(EmptyClipboard() != FALSE, "clear private clipboard");
    auto bitmap = CreateBitmap(3, 2, 1, 32, nullptr);
    if (!bitmap) fail(L"Create CF_BITMAP");
    if (!SetClipboardData(CF_BITMAP, bitmap)) {
        DeleteObject(bitmap);
        fail(L"Write CF_BITMAP");
    }
}
LRESULT CALLBACK imageTarget(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    if (msg!=WM_PASTE) return DefWindowProcW(hwnd,msg,w,l);
    if (!OpenClipboard(hwnd)) return 0;
    BITMAP picture{};
    auto offered=GetClipboardData(CF_BITMAP);
    const bool accepted=offered && GetObjectW(offered,sizeof picture,&picture)==sizeof picture &&
        picture.bmWidth==3 && picture.bmHeight==2;
    CloseClipboard();
    return accepted;
}
void clipboardCore(HWND owner) {
    auto s = Settings::defaults();
    s.text = true;
    const std::wstring text = L"Тест — șină 😀\r\nline 2";
    putText(owner, text);
    const auto seq = GetClipboardSequenceNumber();
    auto current = currentClipboard(owner, seq, false, s);
    expect(current.status == ClipResult::Ready && current.payload.text == text, "text capture");
    expect(GetClipboardSequenceNumber() == seq, "manual read changed clipboard");
    HWND edit=CreateWindowW(L"EDIT",L"",WS_CHILD|ES_MULTILINE|ES_AUTOVSCROLL|ES_AUTOHSCROLL,0,0,100,100,
        owner,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(edit!=nullptr,"private multiline paste target");
    std::wstring expectedText;
    for (unsigned attempt=0;attempt<10;++attempt) {
        SendMessageW(edit,EM_SETSEL,expectedText.size(),expectedText.size());
        SendMessageW(edit,WM_PASTE,0,0);
        expectedText+=text;
        expect(GetClipboardSequenceNumber()==seq,"repeated text paste changed the clipboard sequence");
    }
    std::wstring received(expectedText.size()+1,L'\0');
    received.resize(GetWindowTextW(edit,received.data(),static_cast<int>(received.size())));
    expect(received==expectedText,"native multiline edit did not receive ten Unicode pastes");
    expect(currentClipboard(owner, seq, true, Settings::defaults()).status == ClipResult::Disabled,
           "auto text must be off by default");
    {
        Open clipboard(owner);
        std::atomic_bool busy{};
        std::thread reader([&] { busy = currentClipboard(nullptr, seq, false, s).status == ClipResult::Busy; });
        reader.join();
        expect(busy, "blocked clipboard not reported busy");
    }
    putText(owner, text, 0);
    expect(currentClipboard(owner, seq, true, s).status == ClipResult::Changed, "old sequence read new data");
    expect(currentClipboard(owner, GetClipboardSequenceNumber(), true, s).status == ClipResult::Excluded,
           "CanIncludeInClipboardHistory=0 not honored");
    putText(owner, text, 2);
    expect(currentClipboard(owner, GetClipboardSequenceNumber(), true, s).status == ClipResult::Excluded,
           "ExcludeClipboardContentFromMonitorProcessing not honored");
    expect(currentClipboard(owner, GetClipboardSequenceNumber(), false, s).status == ClipResult::Ready,
           "manual save should permit explicit copy");
    putText(owner, text, 1);
    expect(currentClipboard(owner, GetClipboardSequenceNumber(), true, s).status == ClipResult::Ready,
           "CanIncludeInClipboardHistory=1 not honored");
    for (int i = 0; i < 50; ++i) putText(owner, L"sequence " + std::to_wstring(i));
    expect(currentClipboard(owner, GetClipboardSequenceNumber(), true, s).payload.text == L"sequence 49",
           "rapid clipboard updates returned stale value");
    bitmap(owner);
    const auto imageSequence=GetClipboardSequenceNumber();
    HWND sink=CreateWindowW(L"STATIC",L"",WS_CHILD,0,0,100,100,
        owner,nullptr,GetModuleHandleW(nullptr),nullptr);
    expect(sink && SetWindowLongPtrW(sink,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(imageTarget)),
        "private bitmap paste target");
    for (unsigned attempt=0;attempt<6;++attempt) {
        expect(SendMessageW(sink,WM_PASTE,0,0)==TRUE,"private target did not receive the same bitmap");
        expect(GetClipboardSequenceNumber()==imageSequence,"repeated bitmap read changed the clipboard sequence");
    }
    SendMessageW(edit,WM_PASTE,0,0);
    expect(static_cast<size_t>(GetWindowTextLengthW(edit))==expectedText.size(),"text-only target changed after bitmap");
    DestroyWindow(sink);
    DestroyWindow(edit);
    current = currentClipboard(owner, GetClipboardSequenceNumber(), true, s);
    expect(current.status == ClipResult::Ready && current.payload.dib, "CF_BITMAP synthesis failed");
    auto factory = imagingFactory();
    auto image = decodeImage(factory.Get(), current.payload);
    UINT w{}, h{};
    check(image->GetSize(&w, &h), L"CF_BITMAP dimensions");
    expect(w == 3 && h == 2, "CF_BITMAP dimensions");
    std::cout << "isolation text lock exclusions sequence burst CF_BITMAP: PASS\n";
}
struct AutoTest {
    Worker& worker;
    AutoCapture& capture;
    Settings settings;
    ClipboardMoment seen=clipboardMoment();
    unsigned events{},renders{};
    bool paused{};
    std::vector<WorkResult> saved;
};
LRESULT CALLBACK autoWindow(HWND window,UINT message,WPARAM w,LPARAM l) {
    auto state=reinterpret_cast<AutoTest*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!state) return DefWindowProcW(window,message,w,l);
    if (message==WM_CLIPBOARDUPDATE) {
        const auto event=clipboardMoment();
        if (event!=state->seen) {
            ++state->events;
            state->seen=event;
            if (state->settings.automatic && !state->paused) state->capture.submit(event,state->settings);
        }
        return 0;
    }
    if (message==WM_RENDERFORMAT && w==CF_UNICODETEXT) {
        constexpr wchar_t value[]=L"Delayed snapshot A\r\nȚară 😀";
        put(CF_UNICODETEXT,value,sizeof value);
        ++state->renders;
        return 0;
    }
    if (message==workReady) {
        for (auto& value:state->worker.take()) state->saved.push_back(std::move(value));
        return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
void pump() {
    MSG msg{};
    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
}
template<class Probe> void waitFor(Probe probe,const char* reason,ULONGLONG max=6000) {
    const auto deadline=GetTickCount64()+max;
    do { pump(); if (probe()) return; Sleep(5); } while (GetTickCount64()<deadline);
    throw std::runtime_error(reason);
}
void putDib(HWND owner,int w,int h,bool version5) {
    BITMAPV5HEADER header{};
    header.bV5Size=version5?sizeof header:sizeof(BITMAPINFOHEADER);
    header.bV5Width=w;
    header.bV5Height=h;
    header.bV5Planes=1;
    header.bV5BitCount=32;
    header.bV5Compression=BI_RGB;
    std::vector<BYTE> values(header.bV5Size+static_cast<size_t>(w)*h*4,73);
    memcpy(values.data(),&header,header.bV5Size);
    Open clipboard(owner);
    expect(EmptyClipboard()!=FALSE,"DIB clipboard clear");
    put(version5?CF_DIBV5:CF_DIB,values.data(),values.size());
}
std::string contents(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(file),{}};
}
void autoClipboard(HWND window) {
    auto base=fs::temp_directory_path().lexically_normal();
    if (!base.has_filename()) base=base.parent_path();
    const auto root=base/(L"ClipboardSaver-AutoQA-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    expect(root.is_absolute() && root.parent_path()==base && fs::create_directory(root),"private auto-save sandbox");
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path,ec); }
    } cleanup{root};
    Worker worker(window,root/L"index.tsv");
    AutoCapture capture(worker);
    auto settings=Settings::defaults();
    settings.folder=root/L"export";
    settings.pattern=L"Captured";
    settings.layout=3;
    settings.text=true;
    settings.automatic=true;
    settings.logLevel=3;
    settings.logFolder=root/L"log";
    configureJournal(settings);
    attachJournal([&worker](std::function<void()> write) {
        return worker.enqueue(Worker::Journal,[write=std::move(write)](FileSaver&,const Worker::Sink&){write();});
    });
    struct DetachJournal { ~DetachJournal() { attachJournal({}); } } detachJournal;
    AutoTest state{worker,capture,settings};
    SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&state));
    auto old=SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(autoWindow));
    struct Listener {
        HWND window; LONG_PTR old;
        ~Listener() { RemoveClipboardFormatListener(window); SetWindowLongPtrW(window,GWLP_WNDPROC,old);
            SetWindowLongPtrW(window,GWLP_USERDATA,0); }
    } listener{window,old};
    expect(AddClipboardFormatListener(window)!=FALSE,"private Clipboard Listener registration");
    const auto count=[&](size_t n){return [&state,n]{return state.saved.size()>=n;};};

    auto started=GetTickCount64();
    putText(window,L"Plain text");
    waitFor(count(1),"no TXT export from WM_CLIPBOARDUPDATE");
    std::cout << "WM_CLIPBOARDUPDATE -> TXT " << GetTickCount64()-started << " ms\n";
    expect(contents(state.saved[0].path)=="Plain text","wrong actual TXT output");

    const std::wstring lines=L"Unicode — Țară 😀\r\nSecond line";
    {
        Open held(window);
        expect(EmptyClipboard()!=FALSE,"busy test clipboard clear");
        put(CF_UNICODETEXT,lines.c_str(),(lines.size()+1)*sizeof(wchar_t));
        const auto mark=clipboardMoment();
        // The system notification after CloseClipboard still follows a genuinely busy attempt.
        capture.submit(mark,state.settings);
        Sleep(85);
    }
    waitFor(count(2),"busy clipboard did not recover");
    expect(contents(state.saved[1].path)==utf8(lines),"retry lost Unicode or line breaks");

    std::promise<void> releaseWorker;
    auto heldWorker=releaseWorker.get_future().share();
    expect(worker.enqueue(Worker::User,[heldWorker](FileSaver&,const Worker::Sink&){heldWorker.wait();}),"worker hold");
    {
        Open clipboard(window);
        expect(EmptyClipboard()!=FALSE,"delayed clipboard clear");
        SetClipboardData(CF_UNICODETEXT,nullptr);
    }
    const DWORD oldSequence=GetClipboardSequenceNumber();
    waitFor([&]{return state.renders==1;},"system did not send WM_RENDERFORMAT to the owner");
    putText(window,L"Snapshot B");
    auto oldAttempt=std::make_shared<std::promise<ClipResult::Status>>();
    auto oldResult=oldAttempt->get_future();
    expect(worker.enqueue(Worker::Auto,[oldAttempt,oldSequence,value=state.settings](FileSaver&,const Worker::Sink&) {
        oldAttempt->set_value(currentClipboard(nullptr,oldSequence,true,value).status);
    }),"baseline reproduction queue");
    releaseWorker.set_value();
    waitFor(count(4),"captured items were lost while the storage thread was blocked");
    expect(oldResult.wait_for(std::chrono::seconds(1))==std::future_status::ready &&
        oldResult.get()==ClipResult::Changed,"1.2.3 delayed-read loss was not reproduced");
    expect(contents(state.saved[2].path)==utf8(L"Delayed snapshot A\r\nȚară 😀") &&
        contents(state.saved[3].path)=="Snapshot B","snapshot did not survive clipboard replacement");

    bitmap(window);
    waitFor(count(5),"CF_BITMAP export from native event");
    auto png=contents(state.saved[4].path);
    expect(png.starts_with("\x89PNG\r\n\x1a\n"),"invalid PNG from bitmap");
    {
        Open clipboard(window);
        expect(EmptyClipboard()!=FALSE,"PNG clipboard clear");
        put(RegisterClipboardFormatW(L"PNG"),png.data(),png.size());
    }
    waitFor(count(6),"PNG duplicate outcome missing");
    expect(state.saved[5].duplicate,"cross-format image duplicate was saved");

    for (auto [w,h,v5]:{std::tuple{3840,2160,false},std::tuple{7680,4320,true}}) {
        started=GetTickCount64();
        const auto next=state.saved.size()+1;
        putDib(window,w,h,v5);
        waitFor(count(next),"large DIB export through real listener",15000);
        const auto output=contents(state.saved.back().path);
        const auto u32=[&](int at){return (static_cast<unsigned char>(output[at])<<24)|
            (static_cast<unsigned char>(output[at+1])<<16)|(static_cast<unsigned char>(output[at+2])<<8)|
            static_cast<unsigned char>(output[at+3]);};
        expect(output.starts_with("\x89PNG") && output.size()>24 && u32(16)==w && u32(20)==h,
            "wrong PNG dimensions from native large clipboard event");
        std::cout << w << 'x' << h << " -> PNG " << GetTickCount64()-started << " ms\n";
    }
    auto waitQuiet=[&](size_t oldCount,unsigned events) {
        waitFor([&]{return state.events>events;},"no native clipboard notification");
        const auto until=GetTickCount64()+120;
        waitFor([&]{return GetTickCount64()>=until;}, "settling check");
        expect(state.saved.size()==oldCount,"an excluded or disabled operation wrote a file");
    };
    auto n=state.saved.size();
    auto events=state.events;
    putText(window,L"Excluded",0);
    waitQuiet(n,events);
    events=state.events;
    state.paused=true;
    putText(window,L"Paused");
    waitQuiet(n,events);
    state.paused=false;
    events=state.events;
    state.settings.automatic=false;
    putText(window,L"Manual mode");
    waitQuiet(n,events);
    state.settings.automatic=true;
    state.settings.text=false;
    events=state.events;
    putText(window,L"Disabled text");
    waitQuiet(n,events);
    state.settings.text=true;
    state.settings.folder=root/L"not-a-directory";
    std::ofstream(state.settings.folder)<<"blocked";
    putText(window,L"Write failure");
    waitFor(count(n+1),"storage failure did not reach diagnostics");
    expect(state.saved.back().path.empty() && !state.saved.back().message.empty(),"storage failure was reported as success");
    std::promise<void> releaseQueue;
    auto queueHeld=releaseQueue.get_future().share();
    expect(worker.enqueue(Worker::User,[queueHeld](FileSaver&,const Worker::Sink&){queueHeld.wait();}),"hold queue");
    for (int i=0;i<4;++i)
        expect(worker.saveAuto(settings,{},Payload{Kind::Text,L"Queue "+std::to_wstring(i),{},false}),"bounded queue rejected too soon");
    expect(!worker.saveAuto(settings,{},Payload{Kind::Text,L"Too many",{},false}),"queue count overflow not blocked");
    releaseQueue.set_value();
    waitFor(count(n+5),"retained queue did not drain");
    std::promise<void> releaseBudget;
    auto budgetHeld=releaseBudget.get_future().share();
    expect(worker.enqueue(Worker::User,[budgetHeld](FileSaver&,const Worker::Sink&){budgetHeld.wait();}),"hold byte budget test");
    settings.memory=16;
    Payload big{Kind::Text,std::wstring(6ull<<20,L'A'),{},false};
    const auto retained=big.text.capacity()*sizeof(wchar_t);
    expect(worker.saveAuto(settings,{},std::move(big)),"queue rejected a snapshot within its byte budget");
    expect(!worker.saveAuto(settings,{},Payload{Kind::Text,std::wstring(6ull<<20,L'B'),{},false}),"queue byte budget was not enforced");
    releaseBudget.set_value();
    waitFor(count(n+6),"snapshot held for the byte budget test did not save");
    expect(fs::file_size(state.saved.back().path)==(6ull<<20),"byte budget test output was truncated");
    std::string snapshotTiming;
    constexpr std::string_view metric="Clipboard snapshot captured duration_ms=";
    waitFor([&] {
        const auto journal=contents(logFile(settings.logFolder));
        const auto at=journal.find(metric);
        if (at==std::string::npos) return false;
        snapshotTiming=journal.substr(at+metric.size(),journal.find('\r',at)-(at+metric.size()));
        return !snapshotTiming.empty();
    },"capture timing was not recorded in diagnostics");
    std::cout << "First event to snapshot " << snapshotTiming << " ms (Windows clock)\n";
    std::cout << "Queue count run: retained 4, rejected 1. Byte budget run: retained 1, rejected 1, peak retained payload "
              << retained << " bytes\n";
    std::cout<<"native listener, delayed rendering, busy retry, old queue loss, bounded FIFO, privacy, storage: PASS\n";
}
}
int main() {
    try {
        IsolatedClipboard space;
        auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr)) return 1;
        try { clipboardCore(space.window); autoClipboard(space.window); }
        catch (...) { CoUninitialize(); throw; }
        CoUninitialize();
    } catch (const Unavailable&) {
        std::cerr << "SKIP: Windows did not provide a distinct noninteractive window station. No clipboard writes made.\n";
        return 77;
    } catch (const Error& error) {
        std::cerr << utf8(error.message) << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
