
#pragma once
#include "core.h"
#include <functional>

namespace cs {
enum class LogLevel : unsigned { Error, Warn, Info, Debug };
using LogDispatch = std::function<bool(std::function<void()>)>;
inline constexpr unsigned logFiles = 5;
inline constexpr unsigned logFileLimit = 2u << 20;
void attachJournal(LogDispatch sink);
void configureJournal(const Settings& value,const fs::path& isolatedFolder={});
void journalEvent(LogLevel level, const char* component, const char* event, DWORD code = 0,
                  std::optional<unsigned> durationMs = {}) noexcept;
std::wstring windowsBuild();
struct JournalStatus {
    fs::path folder;
    uint64_t bytes{};
    unsigned files{};
    std::wstring lastError;
};
fs::path defaultLogFolder();
fs::path logFile(const fs::path& root, unsigned slot = 0);
bool isJournalFile(const fs::path& path);
JournalStatus inspectJournal();
void clearJournal();
bool copyDiagnosticText(HWND owner, std::wstring_view text);
}
