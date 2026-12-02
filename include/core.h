
#pragma once
#include "localization.h"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <atomic>
#include <filesystem>
#include <optional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace cs {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

struct Handle {
    HANDLE value{};
    explicit Handle(HANDLE handle = nullptr) : value(handle) {}
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

struct Error : std::exception {
    std::wstring message;
    DWORD code{};
    explicit Error(std::wstring value,DWORD error=0) : message(std::move(value)),code(error) {}
};
[[noreturn]] void fail(const wchar_t* operation, DWORD code = GetLastError());
void check(HRESULT value, const wchar_t* operation);
std::wstring modulePath();
std::wstring errorText();
std::wstring clockLabel(SYSTEMTIME time, bool date);
bool absoluteLocal(const fs::path& path);
void rejectRemote(const fs::path& path);
void ensureLocalDirectory(const fs::path& folder);
std::string utf8(std::wstring_view value);
std::wstring readUnicode(const fs::path& path, size_t maxBytes);
void writeUnicode(const fs::path& path, std::wstring_view text);
void openFolder(const fs::path& path);
void revealFile(const fs::path& path);

struct Key {
    UINT mods, vk;
    bool operator==(const Key&) const = default;
};
enum KeyIndex { OpenKey, SaveKey, QuickKey, PauseKey, KeyCount };
std::wstring keyLabel(Key key);
bool validShortcut(Key key);

enum ChoiceAction { ChooseOnly, CopyItem, PasteItem };
enum WindowPlacement { WindowAuto, WindowCaret, WindowMouse, WindowLast, WindowCorner };

struct Settings {
    static constexpr unsigned currentSchema = 4;
    unsigned schema = 0;
    fs::path folder;
    fs::path logFolder;
    std::wstring pattern = L"{default}";
    int layout = 0, duplicate = 1, collision = 0, theme = 0, prefer = 0, uiLanguage = 0, logLevel = 2;
    unsigned memory = 32, cache = 8;
    bool automatic = false, images = true, text = false, notice = false, successNotice = true;
    bool setupComplete = false;
    bool autorun = false, startTray = false, closeTray = true;
    bool clickCopy = true, closeAfterCopy = true, dismissOnBlur = true;
    bool replaceWinV = false, copyTime = true, clearCache = true, logging = true;
    bool previews = true, hoverImages = true, hoverText = true, previewFade = false, smoothScroll = true;
    unsigned previewDelay = 500, previewClose = 230, previewSize = 560, scrollSpeed = 100, scrollDuration = 145;
    int mainChoice=CopyItem, compactChoice=PasteItem, compactPlacement=WindowAuto;
    int compactWidth=520, compactHeight=462, mainWidth=706, mainHeight=687;
    int compactX=0, compactY=0;
    bool rememberCompactSize=true, lockCompactSize=false, compactPosition=false;
    Key keys[KeyCount]{{MOD_CONTROL | MOD_SHIFT, 'V'}, {MOD_CONTROL, 'S'},
                      {MOD_CONTROL | MOD_ALT, 'S'}, {MOD_CONTROL | MOD_ALT, 'P'}};

    static Settings defaults();
    static Settings load(const fs::path& path);
    void save(const fs::path& path) const;
};
fs::path settingsPath(bool* portableFallback = nullptr);
fs::path updateDownloadFolder();
fs::path localAppFolder();
void setAutorun(bool enabled,bool isolated=false);
bool autorunEnabled(bool isolated=false);

enum class Kind { Text, Image };
fs::path exportPath(const Settings& settings, SYSTEMTIME time, Kind kind, unsigned serial);
std::wstring treePreview(const Settings& settings,const SYSTEMTIME* sampleTime=nullptr);
struct Stamp {
    SYSTEMTIME time{};
    std::wstring id;
};
struct Payload {
    Kind kind = Kind::Text;
    std::wstring text;
    std::vector<BYTE> image;
    bool dib = false;
};
struct ClipResult {
    enum Status { Ready, Busy, Changed, Excluded, Unsupported, Pending, Disabled, TooLarge } status = Unsupported;
    Payload payload;
    DWORD sequence{};
};
struct ClipboardMoment {
    DWORD sequence{};
    HWND owner{};
    bool operator==(const ClipboardMoment&) const = default;
};
inline ClipboardMoment clipboardMoment() { return {GetClipboardSequenceNumber(),GetClipboardOwner()}; }
inline constexpr size_t maxClipboardImage=256ull<<20;
ClipResult currentClipboard(HWND owner, DWORD expected, bool automatic, const Settings& settings,
                            std::optional<Kind> kind = std::nullopt,std::optional<HWND> expectedOwner={});

struct Preview {
    unsigned width{}, height{}, sourceWidth{}, sourceHeight{};
    std::vector<BYTE> pixels;
};
ComPtr<IWICImagingFactory> imagingFactory();
// The decoded source borrows storage from payload until all WIC consumers finish.
ComPtr<IWICBitmapSource> decodeImage(IWICImagingFactory* factory, const Payload& payload);
ComPtr<IWICBitmapSource> decodeImage(IWICImagingFactory*, Payload&&) = delete;
Preview makePreview(IWICImagingFactory* factory, IWICBitmapSource* source, unsigned maxWidth, unsigned maxHeight,
                    bool keepAlpha = false);
void encodePng(IWICImagingFactory* factory, IWICBitmapSource* source, const fs::path& path);

struct SaveResult {
    fs::path path;
    bool duplicate = false;
};
class FileSaver {
    struct Record { std::wstring hash; fs::path file; };
    fs::path indexPath;
    std::vector<Record> records;
    std::map<fs::path,unsigned> nextNumbers;
    Record last;
    bool loaded = false;

    void loadIndex();
    void remember(const Record& record);
public:
    explicit FileSaver(fs::path path) : indexPath(std::move(path)) {}
    SaveResult save(const Settings& settings, const Stamp& stamp, const Payload& payload,
                    const fs::path& explicitFile = {}, const std::atomic_uint* generation = nullptr,
                    unsigned epoch = 0);
};
}
