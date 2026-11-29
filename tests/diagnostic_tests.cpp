
#include "diagnostics.h"
#include <fstream>
#include <iostream>

using namespace cs;
namespace {
void expect(bool value, const char* what) {
    if (!value) throw std::runtime_error(what);
}
void verifyCatalog() {
    for (unsigned entry = 0; entry < static_cast<unsigned>(S::Count); ++entry) {
        for (auto lang : {Language::Russian, Language::English}) {
            std::wstring_view text = tr(static_cast<S>(entry), lang);
            expect(!text.empty() && text.find(L'\ufffd') == text.npos, "missing or damaged translation");
        }
    }
    expect(std::wstring_view(tr(S::SettingsTitle, Language::Russian)) == L"Настройки — Clipboard Saver", "Russian caption encoding");
    expect(std::wstring_view(tr(S::Images, Language::Russian)) == L"Изображения", "Russian sidebar encoding");
    expect(std::wstring_view(tr(S::SettingsTitle, Language::English)) == L"Settings — Clipboard Saver", "English caption");
}
void verifyJournal() {
    Settings settings = Settings::defaults();
    settings.logFolder = fs::current_path() / (L"qa-journal-" + std::to_wstring(GetCurrentProcessId()));
    settings.uiLanguage = 1;
    auto actions = std::vector<std::function<void()>>{};
    attachJournal([&actions](auto operation) { actions.emplace_back(std::move(operation)); return true; });
    auto drain = [&] { for (auto& operation : actions) operation(); actions.clear(); };
    configureJournal(settings);
    clearJournal();
    journalEvent(LogLevel::Debug, "Test", "Disabled at INFO");
    expect(actions.empty(), "DEBUG escaped level filter");
    journalEvent(LogLevel::Error, "Test", "Technical failure", ERROR_ACCESS_DENIED);
    drain();
    auto info = inspectJournal();
    expect(info.files == 1 && info.bytes > 0 && info.lastError.find(L"0x00000005") != std::wstring::npos,
           "missing error code or journal file");
    const auto protectedFile = settings.logFolder / L"unrelated.txt";
    std::ofstream(protectedFile) << "user file";
    for (unsigned i = 0; i < logFiles + 2; ++i) {
        fs::resize_file(logFile(settings.logFolder), logFileLimit);
        journalEvent(LogLevel::Info, "Test", "Test rotation");
        drain();
    }
    info = inspectJournal();
    expect(info.files == logFiles && info.bytes < uint64_t(logFileLimit) * logFiles, "rotation limit exceeded");
    clearJournal();
    expect(inspectJournal().files == 0 && fs::exists(protectedFile), "clear touched unrelated files");
    auto collision = logFile(settings.logFolder, 4);
    std::ofstream(collision) << "unrelated file with a similar name";
    clearJournal();
    expect(fs::exists(collision) && inspectJournal().files == 0, "clear touched a file without the journal signature");
    settings.logging = false;
    configureJournal(settings);
    journalEvent(LogLevel::Error, "Test", "Disabled logger");
    expect(actions.empty() && inspectJournal().files == 0, "disabled logging wrote a file");
    auto config = settings.logFolder / L"compat.ini";
    writeUnicode(config, L"[ClipboardSaver]\r\nmemory=128\r\ncloseTray=0\r\n");
    auto old = Settings::load(config);
    expect(old.memory == 128 && !old.closeTray && old.uiLanguage == 0 && old.logging && old.logLevel == 2, "old INI compatibility");
    settings.save(config);
    old = Settings::load(config);
    expect(old.uiLanguage == 1 && !old.logging && old.logFolder == settings.logFolder, "INI round-trip");
    attachJournal({});
}
}
int main() {
    try {
        verifyCatalog();
        verifyJournal();
        std::cout << "catalogs, INI migration, log level, rotation, bounded file set and clear: PASS\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
