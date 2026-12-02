
#include "core.h"
#include "diagnostics.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <system_error>
#include <array>
#include <cwctype>

namespace cs {
namespace {
fs::path known(REFKNOWNFOLDERID id) {
    wchar_t* location{};
    check(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &location), tr(S::WindowsFolder));
    const auto free = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>(location, CoTaskMemFree);
    return location;
}
constexpr wchar_t section[] = L"ClipboardSaver";
constexpr wchar_t runPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t isolatedRunPath[] = L"Software\\ClipboardSaver\\InstallerQA\\Run";
constexpr wchar_t runValue[] = L"ClipboardSaver";

bool putAll(HANDLE file, const void* data, size_t size) {
    auto bytes = static_cast<const BYTE*>(data);
    while (size) {
        DWORD written{};
        if (!WriteFile(file, bytes, static_cast<DWORD>((std::min)(size, size_t(1 << 20))), &written, nullptr) || !written)
            return false;
        bytes += written;
        size -= written;
    }
    return true;
}
}

void fail(const wchar_t* operation, DWORD code) {
    journalEvent(LogLevel::Error, "Windows", "Operation failed", code);
    wchar_t* buffer{};
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(language() == Language::English ? LANG_ENGLISH : LANG_RUSSIAN, SUBLANG_DEFAULT), reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring detail = buffer ? buffer : tr(S::ErrorCodePrefix) + std::to_wstring(code);
    LocalFree(buffer);
    while (!detail.empty() && iswspace(detail.back())) detail.pop_back();
    throw Error(std::wstring(operation) + L" — " + detail,code);
}
void check(HRESULT value, const wchar_t* operation) {
    if (FAILED(value)) fail(operation, static_cast<DWORD>(value));
}
std::wstring errorText() {
    try { throw; }
    catch (const Error& error) { return error.message; }
    catch (const std::bad_alloc&) { return tr(S::OutOfMemory); }
    catch (const fs::filesystem_error& error) {
        return tr(S::FilesystemErrorPrefix) + std::to_wstring(error.code().value()) + L").";
    }
    catch (...) { return tr(S::OperationFailed); }
}
std::wstring modulePath() {
    std::wstring path(32768, L'\0');
    DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) fail(tr(S::AppPath));
    path.resize(size);
    return path;
}
std::wstring clockLabel(SYSTEMTIME value, bool date) {
    wchar_t text[40]{};
    if (date) swprintf_s(text, L"%04u-%02u-%02u", value.wYear, value.wMonth, value.wDay);
    else swprintf_s(text, L"%02u-%02u-%02u", value.wHour, value.wMinute, value.wSecond);
    return text;
}
bool absoluteLocal(const fs::path& path) {
    const auto& value = path.native();
    return value.size() >= 3 && iswalpha(value[0]) && value[1] == L':' &&
        (value[2] == L'\\' || value[2] == L'/') && value.find(L':', 2) == std::wstring::npos;
}
void rejectRemote(const fs::path& path) {
    if (!absoluteLocal(path) || GetDriveTypeW(path.root_path().c_str()) == DRIVE_REMOTE)
        throw Error(tr(S::RequireLocalPath));
}
void ensureLocalDirectory(const fs::path& folder) {
    rejectRemote(folder);
    auto current = folder.root_path();
    for (const auto& part : folder.relative_path()) {
        if (part.empty()) continue;
        current /= part;
        DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (!CreateDirectoryW(current.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                fail(tr(S::CreateSaveFolder));
            attributes = GetFileAttributesW(current.c_str());
        }
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            throw Error(tr(S::DirectoryRedirect));
    }
}

std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    if (value.size() > INT_MAX) throw Error(tr(S::TextTooLarge));
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
        nullptr, 0, nullptr, nullptr);
    if (!length) fail(tr(S::InvalidUnicode));
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
        result.data(), length, nullptr, nullptr);
    return result;
}
std::wstring readUnicode(const fs::path& path, size_t maxBytes) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    LARGE_INTEGER size{};
    if (!file || !GetFileSizeEx(file.value, &size) || size.QuadPart < 2 || size.QuadPart % 2 ||
        static_cast<unsigned long long>(size.QuadPart) > maxBytes) return {};
    std::wstring result(static_cast<size_t>(size.QuadPart / 2), L'\0');
    DWORD read{};
    if (!ReadFile(file.value, result.data(), static_cast<DWORD>(size.QuadPart), &read, nullptr) ||
        read != size.QuadPart || result.front() != L'\uFEFF') return {};
    result.erase(0, 1);
    return result;
}
void writeUnicode(const fs::path& path, std::wstring_view content) {
    fs::create_directories(path.parent_path());
    auto temp = path;
    temp += L".tmp." + std::to_wstring(GetCurrentProcessId());
    try {
        {
            Handle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!file) fail(tr(S::OpenSettingsFile));
            constexpr wchar_t bom = L'\uFEFF';
            if (!putAll(file.value, &bom, sizeof bom) ||
                !putAll(file.value, content.data(), content.size() * sizeof(wchar_t)) ||
                !FlushFileBuffers(file.value)) fail(tr(S::WriteSettingsFile));
        }
        if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            fail(tr(S::ReplaceSettingsFile));
    } catch (...) {
        DeleteFileW(temp.c_str());
        throw;
    }
}
void openFolder(const fs::path& path) {
    rejectRemote(path);
    if (!fs::is_directory(path)) throw Error(tr(S::FolderNotCreated));
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        throw Error(tr(S::OpenFolderFailed));
}
void revealFile(const fs::path& path) {
    rejectRemote(path);
    PIDLIST_ABSOLUTE item{};
    check(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr), tr(S::FileMissing));
    const auto free = std::unique_ptr<void, decltype(&CoTaskMemFree)>(item, CoTaskMemFree);
    check(SHOpenFolderAndSelectItems(item, 0, nullptr, 0), tr(S::RevealFileOperation));
}
bool validShortcut(Key key) {
    if (key.mods==(MOD_WIN|MOD_SHIFT) && key.vk=='V') return true;
    if (!key.mods || (key.mods&~(MOD_CONTROL|MOD_ALT|MOD_SHIFT)) || !key.vk || key.vk>254 ||
        key.vk==VK_F12 || key.vk==VK_ESCAPE || key.vk==VK_LWIN || key.vk==VK_RWIN) return false;
    if ((key.mods&MOD_ALT) && (key.vk==VK_TAB || key.vk==VK_F4)) return false;
    if ((key.mods&(MOD_CONTROL|MOD_ALT))==(MOD_CONTROL|MOD_ALT) && key.vk==VK_DELETE) return false;
    return true;
}
std::wstring keyLabel(Key key) {
    if (!key.vk) return tr(S::KeyDisabled);
    std::wstring label;
    if (key.mods & MOD_CONTROL) label += L"Ctrl+";
    if (key.mods & MOD_ALT) label += L"Alt+";
    if (key.mods & MOD_SHIFT) label += L"Shift+";
    if (key.mods & MOD_WIN) label += L"Win+";
    if (key.vk>=VK_F1 && key.vk<=VK_F24) return label+L"F"+std::to_wstring(key.vk-VK_F1+1);
    UINT scan = MapVirtualKeyW(key.vk, MAPVK_VK_TO_VSC_EX);
    wchar_t keyName[64]{};
    const LONG param = static_cast<LONG>((scan & 0xff) << 16 | ((scan & 0xff00) ? (1 << 24) : 0));
    if (GetKeyNameTextW(param, keyName, 64)) return label + keyName;
    return label + std::to_wstring(key.vk);
}
Settings Settings::defaults() {
    Settings settings;
    settings.folder = known(FOLDERID_Documents) / L"Clipboard Saver";
    if (!absoluteLocal(settings.folder) || GetDriveTypeW(settings.folder.root_path().c_str()) == DRIVE_REMOTE)
        settings.folder = known(FOLDERID_LocalAppData) / L"Clipboard Saver" / L"Exports";
    return settings;
}
fs::path settingsPath(bool* portableFallback) {
    auto portable = fs::path(modulePath()).parent_path() / L"ClipboardSaver.ini";
    if (!fs::exists(portable.parent_path() / L"installed.flag") && fs::is_regular_file(portable)) {
        Handle file(CreateFileW(portable.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        Handle directory(CreateFileW(portable.parent_path().c_str(), FILE_ADD_FILE, FILE_SHARE_READ | FILE_SHARE_WRITE |
                                     FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        if (file && directory) return portable;
        if (portableFallback) *portableFallback = true;
    }
    return localAppFolder() / L"ClipboardSaver.ini";
}

fs::path localAppFolder() { return known(FOLDERID_LocalAppData) / L"ClipboardSaver"; }
fs::path updateDownloadFolder() { return known(FOLDERID_Downloads) / L"ClipboardSaver"; }

#define CS_BOOL_FIELDS(X) X(automatic) X(images) X(text) X(notice) X(successNotice) X(autorun) X(startTray) X(closeTray) \
    X(clickCopy) X(closeAfterCopy) X(dismissOnBlur) X(replaceWinV) X(copyTime) X(clearCache) X(logging) \
    X(previews) X(hoverImages) X(hoverText) X(previewFade) X(smoothScroll) \
    X(rememberCompactSize) X(lockCompactSize) X(compactPosition)
#define CS_NUMBER_FIELDS(X) X(layout,3) X(duplicate,2) X(collision,1) X(theme,2) X(prefer,1) X(memory,4096) \
    X(cache,256) X(uiLanguage,1) X(logLevel,3) X(previewDelay,5000) X(previewClose,2000) X(previewSize,1200) \
    X(scrollSpeed,400) X(scrollDuration,600) \
    X(compactPlacement,4) X(compactWidth,10000) X(compactHeight,10000) X(mainWidth,10000) X(mainHeight,10000)
#define CS_WIDEN2(x) L##x
#define CS_WIDEN(x) CS_WIDEN2(x)

Settings Settings::load(const fs::path& path) {
    auto s = defaults();
    auto read = [&](const wchar_t* key, const wchar_t* fallback) {
        std::wstring value(32768, L'\0');
        value.resize(GetPrivateProfileStringW(section, key, fallback, value.data(),
                                               static_cast<DWORD>(value.size()), path.c_str()));
        return value;
    };
    auto number = [&](const wchar_t* key, unsigned fallback, unsigned max) {
        UINT value = GetPrivateProfileIntW(section, key, static_cast<INT>(fallback), path.c_str());
        return value <= max ? value : fallback;
    };
    auto folder = fs::path(read(L"folder", s.folder.c_str()));
    s.schema = number(L"schema", 0, UINT_MAX);
    // Older installers can seed a language-only file for a genuinely fresh profile.
    bool legacy=s.schema>0;
    if (!legacy) {
        constexpr const wchar_t* preferences[]{L"folder",L"pattern",L"theme",L"memory",L"automatic",
            L"notice",L"images",L"text",L"autorun",L"startTray",L"logging",L"key0Vk",L"clickCopy"};
        legacy=std::ranges::any_of(preferences,[&](auto key){return !read(key,L"").empty();});
    }
    s.setupComplete=number(L"setupComplete",legacy?1:0,1)==1;
    if (legacy && s.schema<4) { s.theme=1; s.notice=true; }
    if (absoluteLocal(folder)) s.folder = std::move(folder);
    s.logFolder = read(L"logFolder", L"");
    if (!absoluteLocal(s.logFolder)) s.logFolder.clear();
    s.pattern = read(L"pattern", s.pattern.c_str());
    if (s.pattern.empty() || s.pattern.size() > 160) s.pattern = L"{default}";
#define CS_READ_BOOL(field) s.field = number(CS_WIDEN(#field), s.field, 1) == 1;
#define CS_READ_NUMBER(field,max) s.field = static_cast<decltype(s.field)>(number(CS_WIDEN(#field), s.field, max));
    CS_BOOL_FIELDS(CS_READ_BOOL)
    CS_NUMBER_FIELDS(CS_READ_NUMBER)
    if (s.schema<2 && !s.clickCopy) s.mainChoice=s.compactChoice=ChooseOnly;
    s.mainChoice=static_cast<int>(number(L"mainChoice",s.mainChoice,PasteItem));
    s.compactChoice=static_cast<int>(number(L"compactChoice",s.compactChoice,PasteItem));
    auto coordinate=[&](const wchar_t* key) {
        auto text=read(key,L"");
        wchar_t* end{};
        const long value=std::wcstol(text.c_str(),&end,10);
        if (text.empty() || *end || value < -1000000 || value > 1000000) s.compactPosition=false;
        return value;
    };
    if (s.compactPosition) {
        s.compactX=coordinate(L"compactX");
        s.compactY=coordinate(L"compactY");
    }
    s.compactWidth=std::max(410,s.compactWidth);
    s.compactHeight=std::max(295,s.compactHeight);
    s.mainWidth=std::max(600,s.mainWidth);
    s.mainHeight=std::max(400,s.mainHeight);
    s.previewSize = std::max(280u,s.previewSize);
    s.scrollSpeed = std::max(25u,s.scrollSpeed);
    s.scrollDuration = std::max(60u,s.scrollDuration);
#undef CS_READ_BOOL
#undef CS_READ_NUMBER
    for (int i = 0; i < KeyCount; ++i) {
        auto label = L"key" + std::to_wstring(i);
        Key key{number((label + L"Mods").c_str(), s.keys[i].mods, MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN),
                number((label + L"Vk").c_str(), s.keys[i].vk, 254)};
        if (validShortcut(key) || (i!=OpenKey && !key.vk && !key.mods)) s.keys[i]=key;
    }
    return s;
}
void Settings::save(const fs::path& path) const {
    if (schema > currentSchema) throw Error(tr(S::NewerConfig));
    auto persistedPattern=pattern;
    if (pattern.starts_with(L"'") && pattern.ends_with(L"'")) persistedPattern=L"\""+pattern+L"\"";
    std::wstring ini = L"[ClipboardSaver]\r\nschema=" + std::to_wstring(currentSchema) +
        L"\r\nsetupComplete="+std::to_wstring(setupComplete)+L"\r\nfolder=" +
        folder.native() + L"\r\npattern=" + persistedPattern + L"\r\nlogFolder=" + logFolder.native() + L"\r\n";
#define CS_WRITE_BOOL(field) ini += CS_WIDEN(#field) L"=" + std::to_wstring(field) + L"\r\n";
#define CS_WRITE_NUMBER(field,max) CS_WRITE_BOOL(field)
    CS_BOOL_FIELDS(CS_WRITE_BOOL)
    CS_NUMBER_FIELDS(CS_WRITE_NUMBER)
#undef CS_WRITE_BOOL
#undef CS_WRITE_NUMBER
    for (int i = 0; i < KeyCount; ++i) {
        auto label = L"key" + std::to_wstring(i);
        ini += label + L"Mods=" + std::to_wstring(keys[i].mods) + L"\r\n";
        ini += label + L"Vk=" + std::to_wstring(keys[i].vk) + L"\r\n";
    }
    ini+=L"mainChoice="+std::to_wstring(mainChoice)+L"\r\ncompactChoice="+std::to_wstring(compactChoice)+
        L"\r\ncompactX="+std::to_wstring(compactX)+L"\r\ncompactY="+std::to_wstring(compactY)+L"\r\n";
    writeUnicode(path, ini);
}

bool autorunEnabled(bool isolated) {
    const auto path=isolated?isolatedRunPath:runPath;
    const auto expected=L"\""+modulePath()+L"\" --startup";
    std::wstring command(expected.size()+1,L'\0');
    DWORD bytes=static_cast<DWORD>(command.size()*sizeof(wchar_t));
    return RegGetValueW(HKEY_CURRENT_USER,path,runValue,RRF_RT_REG_SZ,nullptr,command.data(),&bytes)==ERROR_SUCCESS &&
        CompareStringOrdinal(command.c_str(),-1,expected.c_str(),-1,TRUE)==CSTR_EQUAL;
}
void setAutorun(bool enabled,bool isolated) {
    const auto path=isolated?isolatedRunPath:runPath;
    if (!enabled) {
        if (!autorunEnabled(isolated)) return;
        LSTATUS result = RegDeleteKeyValueW(HKEY_CURRENT_USER, path, runValue);
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND)
            fail(tr(S::DisableAutorun), result);
        return;
    }
    const auto command=L"\""+modulePath()+L"\" --startup";
    LSTATUS result = RegSetKeyValueW(HKEY_CURRENT_USER, path, runValue, REG_SZ, command.c_str(),
                                    static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    if (result != ERROR_SUCCESS) fail(tr(S::EnableAutorun), result);
}
}
