
#include "core.h"
#include <fstream>
#include <iostream>
#include <cstring>
#include <thread>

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
    expect(currentClipboard(owner, seq, true, Settings::defaults()).status == ClipResult::Unsupported,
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
}
int main() {
    try {
        IsolatedClipboard space;
        auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr)) return 1;
        try { clipboardCore(space.window); }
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
