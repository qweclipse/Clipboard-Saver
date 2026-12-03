
#pragma once
#include "worker.h"
#include "diagnostics.h"
#include "scroll.h"
#include "viewer.h"
#include "updates.h"
#include <commctrl.h>
#include <shellapi.h>
#include <map>
#include <set>

namespace cs {
#ifdef CS_UI_FIXTURE
inline constexpr wchar_t mainClass[] = L"ClipboardSaver.UiFixture";
#else
inline constexpr wchar_t mainClass[] = L"ClipboardSaver.MainWindow";
#endif
inline constexpr UINT openExisting = WM_APP + 20;
inline constexpr UINT trayMessage = WM_APP + 21;
inline constexpr UINT historyTimer = 1;
inline constexpr UINT viewTimer = 2;
inline constexpr UINT historyTimeout = 4;
inline constexpr UINT scrollTimer = 5, hoverTimer = 6, closeTimer = 7, copyTimer = 8, pasteTimer = 9, compactNoticeTimer=10;
inline constexpr UINT updateInstallerTimer=11;
inline constexpr UINT stopForInstall = WM_APP+25, previewLeave = WM_APP+26, updateReady = WM_APP+27, trayGone = WM_APP+28;
inline constexpr UINT updateRestartReady=WM_APP+34, prepareUpdateStop=WM_APP+35;
inline constexpr UINT resourceIcon = 100;

inline constexpr UINT styledScroll=WM_APP+31;
inline constexpr UINT historyOpen=WM_APP+32;
inline constexpr UINT setupAction=WM_APP+33, historyStateChanged=WM_APP+36;
bool settingsInput(HWND settings,const MSG& msg);

enum Control {
    Manual = 101, Automatic, SearchBox, Refresh, SettingsButton, List, Status, SystemSettings, HistoryIndicator,
    All = 120, Images, Text, Favorites, Recent,
    Save = 150, SaveAs, Reveal, Copy, Favorite, Remove, SaveOther, SaveAsOther, ViewItem, CopyAndPaste,
    TrayOpen = 170, TrayCompact, TrayPause, TrayFolder, TrayExit, TrayToggle, TrayUpdates, Scrollbar = 180
};

enum class HistoryState { Unknown, Enabled, Disabled };
S historyStateLabel(HistoryState state);

struct Palette {
    COLORREF back, paper, ink, muted, border, accent, selected, accentText;
    COLORREF sidebar, placeholder, hover, pressed;
    static Palette resolve(int theme);
};
enum class Glyph { Clipboard, Cloud, Refresh, Search, Settings, Grid, Image, Text, Favorite, Star, Recent, Info,
                   Menu, Check, Down, Save, Folder, Diagnostics, Download, Exit, Pause, Toggle, Open, Help };
void putText(HDC dc, std::wstring_view value, RECT bounds, UINT flags, COLORREF color);
void fill(HDC dc, RECT bounds, COLORREF color);
void rounded(HDC dc, RECT bounds, int radius, COLORREF brush, COLORREF pen);
void paintHistoryIndicator(const DRAWITEMSTRUCT& item, HistoryState state, const Palette& palette, HFONT font, UINT dpi);
void drawIcon(HDC dc, Glyph glyph, int x, int y, int size, COLORREF color);
HBITMAP iconBitmap(Glyph glyph,int size,COLORREF color);
int measureText(HFONT font, std::wstring_view value);
bool hovered(HWND window);
void trackHover(HWND window);
void paintFocus(HWND window,HDC dc,RECT bounds,const Palette& palette,UINT dpi);
RECT cardBounds(RECT row, UINT dpi);
RECT cardAction(RECT card,UINT dpi,int action,bool compact);
RECT cardThumbnail(RECT card,UINT dpi,bool compact,bool image);
void styleScrollbar(HWND window,const Palette& palette);
void updateScrollbar(HWND window,int content,int page,int position);
enum class ChildRedraw { Native, AfterBatch };
class ChildLayout {
    struct Child { HWND window; RECT bounds, exposed; UINT flags; };
    HWND parent;
    ChildRedraw redraw;
    std::vector<Child> children;
public:
    explicit ChildLayout(HWND parent,ChildRedraw redraw=ChildRedraw::Native) : parent(parent),redraw(redraw) {}
    void place(HWND child,int x,int y,int width,int height,UINT dpi,bool shown=true);
    void apply();
};
HWND control(HWND host, const wchar_t* cls, const wchar_t* label, DWORD style, int id, DWORD ex = 0);
std::wstring controlText(HWND window);
void moveControl(HWND parent, int id, int x, int y, int width, int height, UINT dpi,bool redraw=true);
HFONT uiFont(UINT dpi, bool bold = false, int points = 10);

struct PasteTarget {
    HWND window{};
    DWORD thread{}, process{};
    bool valid() const;
    static PasteTarget capture(HWND hwnd);
};
RECT fitWindow(RECT area,POINT position,int width,int height);
fs::path installedUninstaller();
unsigned cleanTemporaryFiles(const Settings& settings,const fs::path& config,bool staleOnly);

struct Row {
    Item item;
    std::wstring snippet;
    std::optional<Preview> preview;
    bool details{}, requested{}, searched{}, matched{}, previewFailed{}, previewDeferred{};
    unsigned width{}, height{};
    ULONGLONG lastUsed{};
};
class App {
    HWND window{}, list{}, edit{}, status{}, scrollbar{}, tray{};
    HWND settingsWindow{}, tips{};
    UINT dpi = 96, taskbarCreated{};
    HFONT font{}, bold{};
    HBRUSH pane{}, backBrush{};
    Palette palette{};
    RECT regular{}, resizeStart{};
    bool resizing{}, preparingWindow{}, selectingClipboard{};
    PasteTarget pasteTarget;
    struct PendingPaste { PasteTarget target; DWORD sequence{}; ULONGLONG deadline{}; } pasteJob;
    HWINEVENTHOOK pasteWatch{};
    HICON icon{};
    bool compact{}, trayAdded{}, paused{}, historyDirty{}, listing{}, menuOpen{}, quitting{}, showingCurrent{};
    bool historyAvailable = false;
    HistoryState historyState=HistoryState::Unknown;
    bool historyStateChecked{};
    bool memoryWarning{}, portableFallback{}, settingsReadable=true;
    int category = All;
    std::atomic_uint viewVersion{};
    ClipboardMoment observed{};
    HHOOK hook{};
    bool hotkeys[KeyCount]{};
#ifdef CS_UI_FIXTURE
    static constexpr DWORD fixtureClipboardSequence=394;
    bool fixtureHotkeys{};
    HistoryState fixtureHistoryState=HistoryState::Enabled;
    unsigned fixtureCopies{},fixturePastes{},fixtureMenus{};
#endif
    winrt::event_token historySubscription{}, enabledSubscription{};
    bool historyEvents{}, enabledEvents{};
    winrt::Windows::Foundation::IAsyncOperation<dt::ClipboardHistoryItemsResult> history{nullptr};
    std::unique_ptr<Worker> worker;
    std::unique_ptr<AutoCapture> autoCapture;
    fs::path config;
    std::vector<Row> rows;
    std::vector<size_t> visible;
    std::map<std::wstring, fs::path, std::less<>> saved;
    std::set<std::wstring, std::less<>> favorites;
    std::wstring query;
    S sourceStatus = S::HistorySource;
    int hoverRow = -1, hoverAction = 0;
    int toolbarHeight=59;
    int toolbarWidths[5]{};
    bool recordingShortcut{};
    RECT searchFrame{};
    PixelScroll scroll;
    std::unique_ptr<Viewer> viewer;
    std::optional<Item> hoverItem;
    RECT hoverAnchor{};
    bool hoverArmed{}, ignoreMouseUp{};
    std::wstring pendingClick;
    std::atomic_uint previewEpoch{};
    std::unique_ptr<Updates> updates;
    UpdateRestart updateRestart=UpdateRestart::None;
#ifdef CS_UI_FIXTURE
    std::optional<bool> fixtureUpdateConsent;
    bool loadFixtureUpdate(bool confirm);
#endif

    static LRESULT CALLBACK windowProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK listProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK searchProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK keyboardProc(int, WPARAM, LPARAM);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    void initialize();
    void configureAppJournal();
    void teardown();
    void pollUpdateInstaller();
    void updateTheme();
    void layout();
    void draw(const DRAWITEMSTRUCT&);
    void paintChrome(HDC dc);
    void paintEmpty(HDC dc);
    int rowHeight() const;
    RECT historyRect(size_t index) const;
    void paintHistory(HDC dc,bool buffered);
    void syncScroll();
    void scrollInput(int command,int delta=0);
    void scrollFrame();
    void revealSelection();
    void considerHover(int index,POINT pointer);
    void closePreview();
    void closeHover();
    void leavePreview();
    void showPreview(const Item& item,bool floating);
    void requestLarger(bool quality);
    bool popupForeground(HWND other) const;
    void highlightRow(int index, int action);
    void show(bool useCompact);
    void placeCompact(bool frameChanged);
    void rememberWindow();
    int choiceAction() const { return compact?settings.compactChoice:settings.mainChoice; }
    void cancelChoice();
    void queuePaste(PasteTarget,DWORD);
    void finishPaste();
    void cancelPaste(const char* reason=nullptr);
    static void CALLBACK watchPaste(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
    void hide();
    void listContext(POINT position);
    void trayContext();
    void closeTrayMenu();
    bool updateTray(bool add, const wchar_t* notice = nullptr, bool warning = false);
    void setStatus(std::wstring_view message);
    void setSource(S value);
    void localize();
    void refreshHistory();
    void finishHistory();
    void liveFallback();
    void rebuildList();
    void cancelView();
    void searchItems();
    void requestPreviews();
    bool trimCache(size_t bytesNeeded = 0);
    void processResults();
    void clipboardEvent(ClipboardMoment event);
    void saveCurrent(DWORD sequence, const fs::path& path = {},
                     std::optional<Kind> kind = std::nullopt);
    void saveRow(Row& row, Kind kind, bool choosePath);
    void copyRow(Row& row,bool paste=false);
    void deleteRow(Row& row);
    void starRow(Row& row);
    void readFavorites();
    Row* selection();
    void runCommand(int id);
    void configureHotkeys();
    bool registerShortcut(int index, const Settings& settings);
    void changeMode(bool automatic);
    void togglePause();
    void openSettings();
    void openSetup();
    void stopUpdates();
    void onUpdateReady();
public:
    Settings settings;
    bool applied(const Settings& value, std::wstring& error);
    void skipSetup();
    void recordShortcut(bool active);
    bool background() const { return !IsWindowVisible(window); }
    bool isPaused() const { return paused; }
    HistoryState clipboardHistoryState() const { return historyState; }
    bool checkHistoryState();
    void openHistorySettings(HWND owner);
    std::wstring diagnosticInfo() const;
    bool copyDiagnostics(HWND owner);
    void checkUpdates();
    void downloadUpdate(bool fresh=false);
    void openUpdatePackage();
    void openUpdateFolder();
    bool packageAvailable() const;
    bool packagePortable() const;
    bool updateDownloading() const;
    void cancelUpdates();
    void openRelease();
    std::wstring updateText() const;
    bool updateRunning() const;
    size_t cacheBytes() const;
    size_t clearCache();
    bool resetSettings(std::wstring& error);
    bool updateCancellable() const;
    bool updateConfigured() const;
    bool releaseAvailable() const;
    bool downloadAvailable() const;
    int run(bool startup,UpdateRestart restart);
};

HWND createSettings(HWND owner,App& app,bool wizard=false);
#ifdef CS_UI_FIXTURE
std::vector<Row> fixtureRows();
bool fixtureDwm();
#endif
}
