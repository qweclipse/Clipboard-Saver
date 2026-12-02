
#include "diagnostics.h"
#include <array>
#include <cstring>
#include <mutex>

namespace cs {
namespace {
struct Journal {
    std::mutex stateLock;
    std::mutex fileLock;
    LogDispatch dispatch;
    fs::path root, fallback;
    std::wstring lastError;
    unsigned generation{}, level = 2;
    bool enabled{};
};
Journal& journal() {
    static Journal value;
    return value;
}
constexpr const char* names[]{"ERROR", "WARN", "INFO", "DEBUG"};
constexpr char signature[] = "Clipboard Saver diagnostic journal\r\n";
thread_local bool writingJournal = false;
bool regularLog(const fs::path& path, WIN32_FILE_ATTRIBUTE_DATA& data) {
    return GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) &&
        !(data.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
}
bool ownLog(const fs::path& path, WIN32_FILE_ATTRIBUTE_DATA& data) {
    if (!regularLog(path,data)) return false;
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (!file) return false;
    char header[sizeof signature - 1]{};
    DWORD bytes{};
    return ReadFile(file.value,header,sizeof header,&bytes,nullptr) &&
        bytes == sizeof header && memcmp(header,signature,sizeof header) == 0;
}
uint64_t bytes(const WIN32_FILE_ATTRIBUTE_DATA& data) {
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}
bool append(const fs::path& folder, std::string_view entry) {
    try { ensureLocalDirectory(folder); } catch (...) { return false; }
    auto current = logFile(folder);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    bool exists = GetFileAttributesW(current.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (exists && !ownLog(current,data)) return false;
    if (exists && bytes(data) + entry.size() > logFileLimit) {
        for (unsigned slot = logFiles - 1; slot > 0; --slot) {
            auto source = logFile(folder, slot - 1);
            auto target = logFile(folder, slot);
            if (!ownLog(source,data)) continue;
            if (GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES && !ownLog(target,data)) return false;
            if (!MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) return false;
        }
        exists = false;
    }
    Handle handle(CreateFileW(current.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, exists ? OPEN_EXISTING : CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!handle) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) return false;
    DWORD written{};
    if (!exists && (!WriteFile(handle.value,signature,sizeof signature-1,&written,nullptr) ||
                    written != sizeof signature-1)) return false;
    return WriteFile(handle.value, entry.data(), static_cast<DWORD>(entry.size()), &written, nullptr) &&
           written == entry.size();
}
void write(unsigned generation, const std::string& entry) noexcept {
    struct Scope {
        Scope() { writingJournal = true; }
        ~Scope() { writingJournal = false; }
    } guard;
    try {
        auto& state = journal();
        auto file = std::scoped_lock(state.fileLock);
        fs::path location, fallback;
        {
            std::scoped_lock lock(state.stateLock);
            if (state.generation != generation || !state.enabled) return;
            location = state.root;
            fallback = state.fallback;
        }
        if (append(location, entry)) return;
        if (location != fallback && !fallback.empty() && append(fallback, entry)) {
            std::scoped_lock lock(state.stateLock);
            if (state.generation == generation) state.root = fallback;
        }
    } catch (...) {}
}
std::wstring widenAscii(std::string_view value) {
    return {value.begin(), value.end()};
}
const char* knownCode(DWORD code) {
    switch (code) {
    case ERROR_ACCESS_DENIED: case 0x80070005: return "access denied";
    case ERROR_FILE_NOT_FOUND: case 0x80070002: return "file not found";
    case ERROR_PATH_NOT_FOUND: case 0x80070003: return "path not found";
    case ERROR_SHARING_VIOLATION: case 0x80070020: return "sharing violation";
    case ERROR_DISK_FULL: case 0x80070070: return "disk full";
    case ERROR_HOTKEY_ALREADY_REGISTERED: return "hotkey already registered";
    case ERROR_TIMEOUT: case 0x800705B4: return "timeout";
    default: return "";
    }
}
}

std::wstring windowsBuild() {
    using RtlGetVersionProc = LONG (WINAPI*)(OSVERSIONINFOW*);
    auto handle = GetModuleHandleW(L"ntdll.dll");
    auto proc = GetProcAddress(handle, "RtlGetVersion");
    RtlGetVersionProc get{};
    static_assert(sizeof get == sizeof proc);
    memcpy(&get, &proc, sizeof get);
    OSVERSIONINFOW info{sizeof info};
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    std::wstring arch = system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? L"ARM64" :
        system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? L"x64" : L"x86";
    if (!get || get(&info) < 0) return L"Windows " + arch;
    return L"Windows " + std::to_wstring(info.dwMajorVersion) + L"." + std::to_wstring(info.dwMinorVersion) +
           L"." + std::to_wstring(info.dwBuildNumber) + L" " + arch;
}
void attachJournal(LogDispatch sink) {
    auto& state = journal();
    std::scoped_lock lock(state.stateLock);
    state.dispatch = std::move(sink);
}
fs::path defaultLogFolder() {
    auto directory = fs::path(modulePath()).parent_path();
    if (fs::is_regular_file(directory / L"installed.flag")) return localAppFolder() / L"logs";
    auto candidate = directory;
    for (int i = 0; i < 4 && !candidate.empty(); ++i) {
        std::error_code error;
        if (fs::is_regular_file(candidate / L"CMakeLists.txt", error) &&
            fs::is_regular_file(candidate / L"src" / L"main.cpp", error) &&
            fs::is_regular_file(candidate / L"resources" / L"app.manifest", error))
            return candidate / L"logs";
        auto parent = candidate.parent_path();
        if (parent == candidate) break;
        candidate = std::move(parent);
    }
    return directory / L"logs";
}
void configureJournal(const Settings& value,const fs::path& isolatedFolder) {
    auto fallback=isolatedFolder.empty()?localAppFolder()/L"logs":isolatedFolder;
    auto root=value.logFolder.lexically_normal();
    if (root.empty()) root=isolatedFolder.empty()?defaultLogFolder():isolatedFolder;
    auto& state = journal();
    std::scoped_lock lock(state.stateLock);
    ++state.generation;
    state.root = std::move(root);
    state.fallback = std::move(fallback);
    state.enabled = value.logging;
    state.level = value.logLevel;
}
void journalEvent(LogLevel level, const char* component, const char* event, DWORD code,
                  std::optional<unsigned> durationMs) noexcept {
    // Component and event are invariant literals. Never pass clipboard data, paths, or exception messages.
    if (writingJournal) return;
    try {
        auto& state = journal();
        std::scoped_lock lock(state.stateLock);
        char detail[80]{};
        if (code) {
            const auto why = knownCode(code);
            sprintf_s(detail," (code=0x%08lX%s%s)",code,*why ? ", " : "",why);
        }
        if (level == LogLevel::Error || (level == LogLevel::Warn && code))
            state.lastError = widenAscii(std::string(component) + ": " + event + detail);
        if (!state.dispatch || !state.enabled || static_cast<unsigned>(level) > state.level) return;
        SYSTEMTIME local{};
        GetLocalTime(&local);
        char row[512]{}, duration[48]{};
        if (durationMs) sprintf_s(duration, " duration_ms=%u", *durationMs);
        sprintf_s(row, "%04u-%02u-%02u %02u:%02u:%02u.%03u [%s] [%s] %s%s%s\r\n",
            local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute, local.wSecond, local.wMilliseconds,
            names[static_cast<unsigned>(level)], component, event, detail, duration);
        state.dispatch([epoch = state.generation, entry = std::string(row)] { write(epoch, entry); });
    } catch (...) {}
}
fs::path logFile(const fs::path& root, unsigned slot) {
    if (!slot) return root / L"ClipboardSaver.log";
    return root / (L"ClipboardSaver." + std::to_wstring(slot) + L".log");
}
bool isJournalFile(const fs::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    return ownLog(path,data);
}
JournalStatus inspectJournal() {
    auto& state = journal();
    JournalStatus result;
    {
        std::scoped_lock lock(state.stateLock);
        result.folder = state.root;
        result.lastError = state.lastError;
    }
    for (unsigned slot = 0; slot < logFiles && !result.folder.empty(); ++slot) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (ownLog(logFile(result.folder, slot), data)) {
            ++result.files;
            result.bytes += bytes(data);
        }
    }
    return result;
}
void clearJournal() {
    auto& state = journal();
    auto locked = std::unique_lock(state.fileLock, std::try_to_lock);
    if (!locked.owns_lock()) throw Error(tr(S::LogBusy));
    auto snapshot = inspectJournal();
    if (snapshot.folder.empty() || !snapshot.files) return;
    ensureLocalDirectory(snapshot.folder);
    for (unsigned slot = 0; slot < logFiles; ++slot) {
        auto path = logFile(snapshot.folder, slot);
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (ownLog(path, data) && !DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            fail(tr(S::ClearLogs));
    }
}
bool copyDiagnosticText(HWND owner, std::wstring_view text) {
    constexpr size_t formats = 4;
    std::array<UINT, formats> ids{
        RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
        RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
        RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), CF_UNICODETEXT
    };
    std::array<HGLOBAL, formats> blocks{};
    struct FreeBlocks {
        std::array<HGLOBAL, formats>& values;
        ~FreeBlocks() { for (auto value : values) if (value) GlobalFree(value); }
    } free{blocks};
    for (size_t i = 0; i < blocks.size(); ++i) {
        const bool isText = ids[i] == CF_UNICODETEXT;
        if (!ids[i]) return false;
        const auto size = isText ? (text.size() + 1) * sizeof(wchar_t) : sizeof(DWORD);
        blocks[i] = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
        if (!blocks[i]) return false;
        auto data = GlobalLock(blocks[i]);
        if (!data) return false;
        if (isText && !text.empty()) memcpy(data, text.data(), text.size() * sizeof(wchar_t));
        if (i == 0) *static_cast<DWORD*>(data) = 1;
        GlobalUnlock(blocks[i]);
    }
    if (!OpenClipboard(owner)) return false;
    struct Close { ~Close() { CloseClipboard(); } } close;
    if (!EmptyClipboard()) return false;
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (!SetClipboardData(ids[i], blocks[i])) return false;
        blocks[i] = nullptr;
    }
    return true;
}
}
