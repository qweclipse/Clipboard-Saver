
#include "core.h"
#include <shlwapi.h>
#include <psapi.h>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

using namespace cs;
namespace {
void expect(bool result, const char* reason) {
    if (!result) throw std::runtime_error(reason);
}
template <class Call>
void expectError(Call action, const char* reason) {
    try { action(); }
    catch (const Error&) { return; }
    throw std::runtime_error(reason);
}
std::string bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
fs::path testDirectory() {
    GUID guid{};
    check(CoCreateGuid(&guid), L"Test ID");
    wchar_t id[40]{};
    StringFromGUID2(guid, id, 40);
    auto path = fs::current_path() / L"qa" / id / L"Кириллица_ș_😀";
    fs::create_directories(path);
    return path;
}
Payload dib(unsigned width, unsigned height, bool topDown = true) {
    Payload value;
    value.kind = Kind::Image;
    value.dib = true;
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof header;
    header.bV5Width = static_cast<LONG>(width);
    header.bV5Height = topDown ? -static_cast<LONG>(height) : static_cast<LONG>(height);
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00ff0000;
    header.bV5GreenMask = 0x0000ff00;
    header.bV5BlueMask = 0x000000ff;
    header.bV5AlphaMask = 0xff000000;
    header.bV5CSType = LCS_sRGB;
    auto pitch = 4ull * width;
    value.image.resize(sizeof header + pitch * height);
    std::memcpy(value.image.data(), &header, sizeof header);
    for (unsigned y = 0; y < height; ++y) {
        auto row = value.image.data() + sizeof header + y * pitch;
        for (unsigned x = 0; x < width; ++x) {
            row[x * 4] = static_cast<BYTE>(x);
            row[x * 4 + 1] = static_cast<BYTE>(y);
            row[x * 4 + 2] = 99;
            row[x * 4 + 3] = 127;
        }
    }
    return value;
}
void verifyImage(const fs::path& path, unsigned width, unsigned height, bool topDown) {
    auto content = bytes(path);
    expect(content.starts_with("\x89PNG\r\n\x1a\n"), "expected PNG signature");
    Payload png;
    png.kind = Kind::Image;
    png.image.assign(content.begin(), content.end());
    auto factory = imagingFactory();
    auto source = decodeImage(factory.Get(), png);
    UINT w{}, h{};
    check(source->GetSize(&w, &h), L"PNG dimensions");
    expect(w == width && h == height, "PNG dimensions changed");
    ComPtr<IWICFormatConverter> pixels;
    check(factory->CreateFormatConverter(&pixels), L"PNG pixel converter");
    check(pixels->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                             WICBitmapPaletteTypeCustom), L"PNG pixel format");
    BYTE pixel[4]{};
    WICRect rect{1, 0, 1, 1};
    check(pixels->CopyPixels(&rect, sizeof pixel, sizeof pixel, pixel), L"Read PNG pixel");
    expect(pixel[0] == 1 && pixel[1] == (topDown ? 0 : static_cast<BYTE>(height - 1)) &&
           pixel[2] == 99 && pixel[3] == 127, "PNG color, alpha, or orientation changed");
    auto preview = makePreview(factory.Get(), source.Get(), 120, 90);
    expect(preview.width <= 120 && preview.height <= 90 && preview.sourceWidth == width &&
           preview.sourceHeight == height, "preview bounds incorrect");
}
void memory(const char* label) {
    PROCESS_MEMORY_COUNTERS_EX counters{sizeof counters};
    using Counter = PROCESS_MEMORY_COUNTERS;
    expect(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<Counter*>(&counters), sizeof counters) != FALSE,
           "failed to sample memory");
    std::cout << label << " working_mib=" << counters.WorkingSetSize / 1048576.0
              << " private_mib=" << counters.PrivateUsage / 1048576.0
              << " peak_working_mib=" << counters.PeakWorkingSetSize / 1048576.0
              << " peak_private_commit_mib=" << counters.PeakPagefileUsage / 1048576.0 << '\n';
}
void imageTest(const fs::path& root, unsigned width, unsigned height, bool topDown) {
    FileSaver saver(root / L"index.tsv");
    auto s = Settings::defaults();
    s.folder = root / L"images";
    s.layout = 3;
    s.duplicate = 1;
    Stamp stamp{{2026, 11, 0, 29, 16, 42, 15, 50}, {}};
    memory("before_fixture");
    SaveResult result;
    {
        auto image = dib(width, height, topDown);
        memory("fixture_loaded");
        const auto begin = std::chrono::steady_clock::now();
        result = saver.save(s, stamp, image);
        std::cout << "png=" << width << 'x' << height << " save_ms="
                  << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count()
                  << " png_bytes=" << fs::file_size(result.path) << '\n';
        memory("after_save_held");
    }
    memory("after_release");
    verifyImage(result.path, width, height, topDown);
}
void coreTest(const fs::path& root) {
    auto s = Settings::defaults();
    s.folder = root / L"экспорт";
    Stamp stamp{{2026, 11, 0, 29, 16, 42, 15, 50}, L"sample"};
    auto config = root / L"Настройки.ini";
    auto index = root / L"index.tsv";
    const std::wstring text = L"Синтетика\r\nOrhei: țară, șosea\r\nEmoji 😀\n";
    Payload sample{Kind::Text, text, {}, false};
    FileSaver saver(index);
    s.duplicate = 0;
    constexpr const wchar_t* expected[]{L"2026-11-29\\16-42-15.txt", L"Text\\2026-11-29_16-42-15.txt",
        L"Text\\2026-11-29\\16-42-15.txt", L"2026-11-29_16-42-15.txt"};
    for (int layout = 0; layout < 4; ++layout) {
        s.layout = layout;
        auto file = saver.save(s, stamp, sample);
        expect(file.path == s.folder / expected[layout], "unexpected layout");
        expect(bytes(file.path) == utf8(text), "UTF-8 text and line endings changed");
        expect(treePreview(s).find(L".png") != std::wstring::npos, "directory preview omits PNG");
    }
    auto second = saver.save(s, stamp, sample);
    expect(second.path.stem().native().ends_with(L"_001"), "collision suffix");
    s.collision = 1;
    expectError([&] { saver.save(s, stamp, sample); }, "collision policy did not abort");
    expectError([&] { saver.save(s, stamp, sample, second.path); }, "Save As overwrote an existing file");
    expect(bytes(second.path) == utf8(text), "existing file was changed");
    s.duplicate = 1;
    s.pattern = L"test_{date}_{time}_{ms}_{type}_{n}";
    auto tracked = saver.save(s, stamp, sample);
    expect(tracked.path.filename().native().starts_with(L"test_2026-11-29_16-42-15_050_Text_"), "name tokens");
    expect(saver.save(s, stamp, sample).duplicate, "sequential duplicate not skipped");
    auto saveAs = saver.save(s, stamp, sample, s.folder / L"Ручной выбор");
    expect(!saveAs.duplicate && saveAs.path.extension() == L".txt", "Save As did not create selected file");
    s.duplicate = 2;
    s.pattern = L"index_{n}";
    saver.save(s, stamp, Payload{Kind::Text, L"index one", {}, false});
    auto indexed = saver.save(s, stamp, Payload{Kind::Text, L"index two", {}, false});
    FileSaver afterRestart(index);
    expect(afterRestart.save(s, stamp, Payload{Kind::Text, L"index two", {}, false}).path == indexed.path,
           "persisted duplicate index did not return original target");
    expect(afterRestart.save(s, stamp, Payload{Kind::Text, L"index one", {}, false}).duplicate,
           "older saved hash missing");
    s.layout = 3;
    s.duplicate = 0;
    s.collision = 0;
    s.pattern = L"Мои скриншоты";
    auto one = saver.save(s, stamp, sample);
    auto two = saver.save(s, stamp, sample);
    expect(one.path.filename() == L"Мои скриншоты_001.txt" &&
           two.path.filename() == L"Мои скриншоты_002.txt", "plain Unicode numbering");
    FileSaver numberedRestart(root / L"numbered.tsv");
    expect(numberedRestart.save(s, stamp, sample).path.filename() == L"Мои скриншоты_003.txt",
           "numbering restarted over existing files");
    expect(treePreview(s,&stamp.time).find(L"Мои скриншоты_001.png") != std::wstring::npos,
           "storage and preview use different numbering");
    s.collision=1;
    FileSaver stopOnCollision(root / L"stop.tsv");
    expectError([&]{ stopOnCollision.save(s,stamp,sample); },"explicit collision rejection was ignored");
    s.collision=0;
    s.pattern=L"Снимок_{date}_{n}";
    expect(exportPath(s,stamp.time,Kind::Image,999).filename()==L"Снимок_2026-11-29_999.png" &&
           exportPath(s,stamp.time,Kind::Image,1000).filename()==L"Снимок_2026-11-29_1000.png",
           "minimum serial width or token expansion");
    s.pattern=L"Screenshot_{date}";
    auto named=saver.save(s,stamp,sample);
    auto collision=saver.save(s,stamp,sample);
    auto collision2=saver.save(s,stamp,sample);
    expect(named.path.filename()==L"Screenshot_2026-11-29.txt" &&
           collision.path.filename()==L"Screenshot_2026-11-29_001.txt" &&
           collision2.path.filename()==L"Screenshot_2026-11-29_002.txt", "automatic collision suffix");
    s.pattern=L"Race_{n}";
    fs::path race[2];
    std::exception_ptr errors[2];
    auto write=[&](int i) {
        try {
            FileSaver fileSaver(root / (L"parallel-"+std::to_wstring(i)+L".tsv"));
            race[i]=fileSaver.save(s,stamp,Payload{Kind::Text,std::to_wstring(i),{},false}).path;
        } catch (...) { errors[i]=std::current_exception(); }
    };
    std::jthread firstWriter(write,0), secondWriter(write,1);
    firstWriter.join();
    secondWriter.join();
    for (auto error:errors) if (error) std::rethrow_exception(error);
    expect(race[0]!=race[1] && bytes(race[0])=="0" && bytes(race[1])=="1" &&
           fs::exists(s.folder/L"Race_001.txt") && fs::exists(s.folder/L"Race_002.txt"),
           "parallel atomic publication lost data");
    s.pattern=L"Dedup";
    s.duplicate=1;
    expect(!saver.save(s,stamp,sample).duplicate && saver.save(s,stamp,sample).duplicate &&
           !fs::exists(s.folder/L"Dedup_002.txt"), "plain numbering bypassed content deduplication");
    for (auto invalid:{L"",L"bad*",L"bad.",L"bad ",L"NUL.dat",L"{date",L"bad}"}) {
        s.pattern=invalid;
        expectError([&] { exportPath(s,stamp.time,Kind::Text,1); }, "invalid file name accepted");
    }
    s.pattern.assign(161,L'a');
    expectError([&] { exportPath(s,stamp.time,Kind::Text,1); }, "long template accepted");
    s.pattern = L"../bad";
    expectError([&] { exportPath(s, stamp.time, Kind::Text, 1); }, "traversal was accepted");
    s.pattern = L"CON";
    expectError([&] { exportPath(s, stamp.time, Kind::Text, 1); }, "reserved device name accepted");
    s.pattern = L"{unknown}";
    expectError([&] { exportPath(s, stamp.time, Kind::Text, 1); }, "unknown template token accepted");
    s.pattern = L"Рабочие материалы";
    s.keys[QuickKey]={};
    s.save(config);
    auto loaded = Settings::load(config);
    expect(loaded.folder == s.folder && loaded.pattern == s.pattern && loaded.layout == s.layout &&
           loaded.collision == s.collision && loaded.duplicate == s.duplicate && loaded.keys[OpenKey] == s.keys[OpenKey] && loaded.keys[QuickKey] == Key{},
           "settings did not round-trip");
    s.pattern=L"'Notes'";
    s.save(config);
    expect(Settings::load(config).pattern==s.pattern,"literal apostrophes were lost in the INI");
    for (auto legacyVersion : {L"1.0",L"1.1"}) {
        const auto legacy=root / (std::wstring(legacyVersion)+L".ini");
        std::wstring old=L"[ClipboardSaver]\r\nfolder="+s.folder.native()+L"\r\nmemory=128\r\ntext=1\r\n";
        if (std::wstring_view(legacyVersion)==L"1.1")
            old+=L"uiLanguage=1\r\nlogging=0\r\ntheme=2\r\n";
        writeUnicode(legacy,old);
        auto upgraded=Settings::load(legacy);
        expect(upgraded.schema==0 && upgraded.memory==128 && upgraded.text && upgraded.folder==s.folder &&
               upgraded.previews && upgraded.previewDelay==500 && upgraded.smoothScroll,
               "legacy values or defaults changed");
        if (std::wstring_view(legacyVersion)==L"1.1")
            expect(upgraded.uiLanguage==1 && !upgraded.logging && upgraded.theme==2,"1.1 settings were lost");
        upgraded.previewDelay=350;
        upgraded.previewSize=670;
        upgraded.scrollSpeed=120;
        upgraded.save(legacy);
        const auto after=Settings::load(legacy);
        expect(after.schema==Settings::currentSchema && after.previewDelay==350 && after.previewSize==670 &&
               after.scrollSpeed==120 && after.memory==128 && after.folder==s.folder,"migration did not round-trip");
    }
    const auto legacyClick=root / L"legacy-click.ini";
    writeUnicode(legacyClick,L"[ClipboardSaver]\r\nschema=1\r\nclickCopy=0\r\n");
    const auto migratedClick=Settings::load(legacyClick);
    expect(migratedClick.mainChoice==ChooseOnly && migratedClick.compactChoice==ChooseOnly,
           "old explicit select-only preference was ignored");
    writeUnicode(legacyClick,L"[ClipboardSaver]\r\nschema=1\r\nclickCopy=1\r\n");
    auto placement=Settings::load(legacyClick);
    expect(placement.mainChoice==CopyItem && placement.compactChoice==PasteItem,
           "legacy copy and compact paste defaults");
    placement.mainChoice=PasteItem;
    placement.compactChoice=CopyItem;
    placement.compactPlacement=WindowLast;
    placement.compactPosition=true;
    placement.compactX=-1234;
    placement.compactY=-20;
    placement.compactWidth=606;
    placement.compactHeight=490;
    placement.lockCompactSize=true;
    placement.mainWidth=844;
    placement.save(legacyClick);
    const auto geometry=Settings::load(legacyClick);
    expect(geometry.mainChoice==PasteItem && geometry.compactChoice==CopyItem &&
           geometry.compactPlacement==WindowLast && geometry.compactPosition &&
           geometry.compactX==-1234 && geometry.compactY==-20 &&
           geometry.compactWidth==606 && geometry.compactHeight==490 &&
           geometry.mainWidth==844 && geometry.lockCompactSize,
           "selection and window settings did not round-trip independently");
    writeUnicode(legacyClick,L"[ClipboardSaver]\r\nschema=2\r\ncompactPosition=1\r\ncompactX=bad\r\ncompactY=22\r\n");
    expect(!Settings::load(legacyClick).compactPosition,"invalid saved position was accepted");
    const auto future=root / L"future.ini";
    writeUnicode(future,L"[ClipboardSaver]\r\nschema=900\r\n");
    const auto original=bytes(future);
    expectError([&]{ Settings::load(future).save(future); },"future schema was overwritten");
    expect(bytes(future)==original,"future configuration changed");
    s.memory = 128;
    s.save(config);
    expect(Settings::load(config).memory == 128, "atomic settings replace failed");
    s.duplicate = 0;
    auto blocker = root / L"file-as-folder";
    std::ofstream(blocker) << "existing";
    expectError([&] { saver.save(s, stamp, sample, blocker / L"inside"); }, "file as folder accepted");
    expect(bytes(blocker) == "existing", "directory failure affected existing file");
    wchar_t unavailable = L'Z';
    auto letters = GetLogicalDrives();
    while (unavailable >= L'A' && letters & (1u << (unavailable - L'A'))) --unavailable;
    if (unavailable >= L'A')
        expectError([&] { saver.save(s, stamp, sample, std::wstring(1, unavailable) + L":\\missing\\file"); },
                    "missing drive accepted");
    std::atomic_uint cancelled{2};
    expectError([&] { saver.save(s, stamp, sample, {}, &cancelled, 1); }, "obsolete automatic job published a file");
    auto invalid = dib(2, 2);
    invalid.image.resize(124);
    expectError([&] { saver.save(s, stamp, invalid); }, "truncated DIB accepted");
    std::cout << "layouts unicode collision SaveAs duplicates settings missing-drive non-directory cancelled-job malformed-DIB: PASS\n";
}
}
int main(int argc, char** argv) {
    auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return 1;
    int exitCode = 0;
    try {
        auto root = testDirectory();
        if (argc == 1) coreTest(root);
        else {
            unsigned width = static_cast<unsigned>(std::stoul(argv[1]));
            unsigned height = static_cast<unsigned>(std::stoul(argv[2]));
            imageTest(root, width, height, argc == 3);
        }
    } catch (const Error& error) {
        std::cerr << utf8(error.message) << '\n';
        exitCode = 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        exitCode = 1;
    }
    CoUninitialize();
    return exitCode;
}
