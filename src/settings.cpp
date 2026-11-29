#include "app.h"
#include <shobjidl.h>
#include <psapi.h>
#include <dwmapi.h>
#include <uxtheme.h>

namespace cs {
namespace {
enum Id {
    Autorun = 401, StartTray, CloseTray, Notice, ClickCopy, CloseCopy, Dismiss, Theme,
    Mode, AutoImages, AutoText, Preferred, SuccessNotice, Replace, KeyOpen, KeySave, KeyQuick, KeyPause,
    Folder, Browse, Layout, Pattern, Duplicate, Collision, TimeFrom, Tree, Memory, Cache, ClearCache,
    Stats, Module, AppFolder, Reset, Apply, Confirm, Cancel,
    LanguageBox = 445, Logging, LogLevelBox, LogFolder, LogBrowse, LogDefault, LogDetails, LogLatest,
    LogOpenFolder, LogClear, DiagText, DiagRefresh, DiagCopy,
    HelpAutoRun = 470, HelpText, HelpWin, HelpLayout, HelpPattern, HelpDuplicate, HelpTime, HelpMemory, HelpCache, HelpLog,
    SectionGeneral = 500, SectionModes, SectionKeys, SectionSaving, SectionMemory, SectionDiagnostics, SectionAbout, SectionPreview, SectionUpdates,
    PreviewMaster=600, HoverImages, HoverText, PreviewDelay, PreviewClose, PreviewSize, PreviewFade,
    SmoothScroll, ScrollSpeed, ScrollDuration, UpdateInfo, UpdateCheck, UpdateDownload, UpdatePage, UpdateCancel, MainChoice, CompactChoice, RememberSize, LockSize, CompactAnchor, ResetGeometry
};
struct Field {
    HWND window;
    int page, x, y, w, h;
};
struct Group { int page; RECT bounds; };
struct Hint {
    int id;
    S text;
};
constexpr Hint help[]{
    {HelpAutoRun, S::HintAutorun},
    {HelpText, S::HintText},
    {HelpWin, S::HintWinV},
    {HelpLayout, S::HintLayout},
    {HelpPattern, S::HintPattern},
    {HelpDuplicate, S::HintDuplicate},
    {HelpTime, S::HintTimestamp},
    {HelpMemory, S::HintMemory},
    {HelpCache, S::HintCache},
    {HelpLog, S::HintLog},
};
class Options {
    App& app;
    HWND owner, window{}, tips{};
    UINT dpi = 96;
    int scroll = 0, selectedPage = 0, header = 58;
    UINT fontDpi{};
    HFONT font{}, heading{};
    HBRUSH paper{}, backdrop{};
    Palette colors{};
    std::vector<Field> fields;
    std::vector<Group> groups;
    Settings draft;
    bool loading = false;

    void build();
    void layout();
    void fill();
    void updateTree();
    void memoryStats();
    Settings values();
    void browse(bool logs = false);
    void diagnostics();
    void diagnosticCommand(int id);
    void group(int page, S title, int x, int y, int width, int height);
    void updateTips();
    void updatePanel();
    void paintComboItem(const DRAWITEMSTRUCT&);
    static LRESULT CALLBACK paintCombo(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void paletteChanged();
    void paintButton(const DRAWITEMSTRUCT&);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK capture(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK paintCheckbox(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    HWND add(int page, int id, const wchar_t* cls, const wchar_t* label, DWORD style, int x, int y, int w, int h);
    void label(int page, const wchar_t* text, int x, int y, int w = 330, int h = 20);
    void checkbox(int page, int id, const wchar_t* text, int x, int y, int w = 378);
    void combo(int page, int id, int x, int y, int w, std::initializer_list<const wchar_t*> options);
    void hint(int page, int id, int x, int y);
    void apply(bool close);
public:
    Options(HWND parent, App& app) : app(app), owner(parent), draft(app.settings) {}
    ~Options() {
        if (font) DeleteObject(font);
        if (heading) DeleteObject(heading);
        if (paper) DeleteObject(paper);
        if (backdrop) DeleteObject(backdrop);
    }
    static HWND create(HWND owner, App& app);
};

HWND Options::add(int page, int id, const wchar_t* cls, const wchar_t* labelText, DWORD style, int x, int y, int w, int h) {
    HWND child = control(window, cls, labelText, style, id);
    fields.push_back({child, page, x, y, w, h});
    return child;
}
void Options::label(int page, const wchar_t* text, int x, int y, int w, int h) {
    add(page, 0, WC_STATICW, text, SS_LEFT, x, y, w, h);
}
void Options::checkbox(int page, int id, const wchar_t* text, int x, int y, int w) {
    auto child = add(page, id, WC_BUTTONW, text, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, w, 25);
    SetWindowSubclass(child, paintCheckbox, 1, reinterpret_cast<DWORD_PTR>(this));
}
void Options::combo(int page, int id, int x, int y, int w, std::initializer_list<const wchar_t*> items) {
    auto c = add(page, id, WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_HASSTRINGS |
                 CBS_OWNERDRAWFIXED | WS_VSCROLL, x, y, w, 210);
    SetWindowSubclass(c, paintCombo, 1, reinterpret_cast<DWORD_PTR>(this));
    for (auto item : items) SendMessageW(c, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
}
void Options::hint(int page, int id, int x, int y) {
    HWND button = add(page, id, WC_BUTTONW, L"?", WS_TABSTOP | BS_OWNERDRAW, x, y, 25, 23);
    for (const auto& h : help) if (h.id == id) {
        TOOLINFOW info{sizeof info};
        info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        info.hwnd = window;
        info.uId = reinterpret_cast<UINT_PTR>(button);
        info.lpszText = const_cast<wchar_t*>(tr(h.text));
        SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
}


void Options::group(int page, S title, int x, int y, int width, int height) {
    groups.push_back({page, {x,y,x+width,y+height}});
    add(page, -2, WC_STATICW, tr(title), SS_LEFT, x+15,y+12,width-30,22);
}
void Options::build() {
    constexpr S sections[]{S::General, S::Modes, S::Shortcuts, S::Saving, S::Performance, S::Diagnostics, S::About, S::PreviewSettings, S::Updates};
    for (int i = 0; i < 9; ++i)
        control(window, WC_BUTTONW, tr(sections[i]), WS_TABSTOP | BS_OWNERDRAW, SectionGeneral + i);
    tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX |
        TTS_NOANIMATE | TTS_NOFADE,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowTheme(tips, L"", L"");
    updateTips();

    group(0, S::StartupNotifications, 16, 60, 352, 187);
    checkbox(0, Autorun, tr(S::Autorun), 31, 101, 266);
    hint(0, HelpAutoRun, 330, 102);
    checkbox(0, StartTray, tr(S::StartTray), 31, 136, 318);
    checkbox(0, CloseTray, tr(S::CloseTray), 31, 171, 318);
    checkbox(0, Notice, tr(S::Notifications), 31, 206, 318);
    group(0, S::CompactWindow, 16, 259, 352, 158);
    checkbox(0, CloseCopy, tr(S::CloseAfterCopy), 31, 299, 318);
    checkbox(0, Dismiss, tr(S::CloseOnBlur), 31, 333, 318);
    group(0, S::Appearance, 382, 60, 354, 187);
    label(0, tr(S::Theme), 397, 102, 321);
    combo(0, Theme, 397, 124, 323, {tr(S::SystemTheme), tr(S::LightTheme), tr(S::DarkTheme)});
    label(0, tr(S::InterfaceLanguage), 397, 169, 323, 26);
    combo(0, LanguageBox, 397, 196, 323, {tr(S::Russian), tr(S::English)});

    group(1, S::SaveMode, 16, 60, 352, 235);
    combo(1, Mode, 31, 103, 320, {tr(S::ManualSave), tr(S::AutomaticSave)});
    checkbox(1, AutoImages, tr(S::AutoImages), 31, 151, 318);
    checkbox(1, AutoText, tr(S::AutoText), 31, 188, 290);
    hint(1, HelpText, 330, 188);
    checkbox(1, SuccessNotice, tr(S::SuccessNotification), 31, 225, 318);
    group(1, S::PreferredFormat, 382, 60, 354, 235);
    combo(1, Preferred, 397, 103, 323, {tr(S::PngImage), tr(S::Utf8Text)});
    label(1, tr(S::FormatExplanation), 397, 153, 323, 65);
    label(1, tr(S::TextWarning), 397, 224, 323, 53);

    group(2, S::Shortcuts, 16, 60, 720, 248);
    label(2, tr(S::ShortcutInstruction), 31, 99, 675);
    const wchar_t* keyNames[]{tr(S::OpenCompact), tr(S::SaveSelected), tr(S::QuickSave), tr(S::TogglePause)};
    for (int i = 0; i < KeyCount; ++i) {
        const int y = 134 + i * 40;
        label(2, keyNames[i], 31, y+5, 451);
        auto child = add(2, KeyOpen+i, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | ES_READONLY | ES_CENTER,
                         497,y,221,29);
        SetWindowSubclass(child,capture,1,reinterpret_cast<DWORD_PTR>(this));
    }
    group(2, S::CompactWindow, 16, 320, 720, 90);
    checkbox(2, Replace, tr(S::ReplaceWinV), 31, 363, 622);
    hint(2, HelpWin, 689, 363);

    group(3, S::BaseFolder, 16, 60, 720, 88);
    add(3, Folder, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 31,102,544,29);
    add(3, Browse, WC_BUTTONW, tr(S::Browse), WS_TABSTOP | BS_OWNERDRAW, 586,101,133,31);
    group(3, S::FolderStructure, 16, 160, 352, 311);
    hint(3, HelpLayout, 330, 171);
    combo(3, Layout, 31,202,321, {tr(S::ByDate),tr(S::ByType),tr(S::ByTypeAndDate),tr(S::FlatFolders)});
    label(3, tr(S::TimeInFilename), 31,250,272);
    hint(3, HelpTime, 330,246);
    combo(3, TimeFrom, 31,275,321, {tr(S::CopyTime),tr(S::SaveTime)});
    label(3, tr(S::PreviewStructure), 31,324,317);
    add(3, Tree, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
        31,350,321,104);
    group(3, S::ExportOptions, 382,160,354,311);
    label(3, tr(S::FilenamePattern), 397,203,268);
    hint(3, HelpPattern, 696,199);
    auto pattern = add(3, Pattern, WC_EDITW,L"",WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,397,228,323,28);
    SendMessageW(pattern, EM_SETLIMITTEXT,160,0);
    label(3, tr(S::Duplicates), 397,275,264);
    hint(3, HelpDuplicate,696,271);
    combo(3, Duplicate,397,300,323, {tr(S::DedupOff),tr(S::DedupConsecutive),tr(S::DedupAny)});
    label(3, tr(S::NameCollision),397,348,314);
    combo(3, Collision,397,373,323, {tr(S::UniqueSuffix),tr(S::AbortSave)});

    group(4, S::Performance,16,60,352,272);
    label(4,tr(S::SoftMemoryLimit),31,103,283);
    hint(4,HelpMemory,330,99);
    HWND memory = add(4, Memory, WC_COMBOBOXW,L"",WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL,31,128,321,205);
    SetWindowSubclass(memory,paintCombo,1,reinterpret_cast<DWORD_PTR>(this));
    for (auto item : {L"16",L"32",L"64",L"128",L"256",tr(S::Unlimited)})
        SendMessageW(memory,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(item));
    label(4,tr(S::MaxPreviewCache),31,178,281);
    hint(4,HelpCache,330,174);
    add(4, Cache, WC_EDITW,L"",WS_BORDER | WS_TABSTOP | ES_NUMBER,31,203,321,28);
    checkbox(4, ClearCache,tr(S::ClearPreviewCache),31,253,321);
    group(4,S::TechnicalSummary,382,60,354,272);
    add(4,Stats,WC_STATICW,L"",SS_LEFT,397,102,323,125);
    label(4,tr(S::PreviewPolicy),397,232,323,79);

    group(5,S::LogSettings,16,60,720,230);
    checkbox(5,Logging,tr(S::LogEnabled),31,101,286);
    hint(5,HelpLog,311,101);
    label(5,tr(S::LogLevel),386,108,94);
    combo(5,LogLevelBox,482,101,237,{L"ERROR",L"WARN",L"INFO",L"DEBUG"});
    label(5,tr(S::LogFolder),31,148,321);
    add(5,LogFolder,WC_EDITW,L"",WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,31,173,398,28);
    add(5,LogBrowse,WC_BUTTONW,tr(S::Browse),WS_TABSTOP | BS_OWNERDRAW,439,172,119,30);
    add(5,LogDefault,WC_BUTTONW,tr(S::DefaultLogFolder),WS_TABSTOP | BS_OWNERDRAW,569,172,150,30);
    add(5,LogDetails,WC_STATICW,L"",SS_LEFT,31,212,687,21);
    add(5,LogLatest,WC_BUTTONW,tr(S::OpenLatestLog),WS_TABSTOP | BS_OWNERDRAW,31,244,218,30);
    add(5,LogOpenFolder,WC_BUTTONW,tr(S::OpenLogsFolder),WS_TABSTOP | BS_OWNERDRAW,260,244,226,30);
    add(5,LogClear,WC_BUTTONW,tr(S::ClearLogs),WS_TABSTOP | BS_OWNERDRAW,497,244,222,30);
    group(5,S::TechnicalSummary,16,302,720,214);
    add(5,DiagText,WC_EDITW,L"",WS_BORDER | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
        31,343,688,116);
    add(5,DiagRefresh,WC_BUTTONW,tr(S::RefreshDiagnostics),WS_TABSTOP | BS_OWNERDRAW,31,472,236,30);
    add(5,DiagCopy,WC_BUTTONW,tr(S::CopyDiagnostics),WS_TABSTOP | BS_OWNERDRAW,278,472,265,30);

    group(6,S::About,16,60,720,255);
    auto versionLabel = std::wstring(tr(S::AppTitle)) + L" " + version + L" · x64";
    label(6,versionLabel.c_str(),31,102,675);
    label(6,tr(S::AboutDescription),31,136,670,66);
    label(6,tr(S::Executable),31,194,675);
    add(6,Module,WC_EDITW,modulePath().c_str(),WS_BORDER | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
        31,218,688,29);
    add(6,AppFolder,WC_BUTTONW,tr(S::OpenAppFolder),WS_TABSTOP | BS_OWNERDRAW,31,261,280,33);
    add(6,Reset,WC_BUTTONW,tr(S::ResetDefaults),WS_TABSTOP | BS_OWNERDRAW,322,261,397,33);


    group(7,S::PreviewSettings,16,60,352,369);
    checkbox(7,PreviewMaster,tr(S::EnablePreview),31,98,320);
    checkbox(7,HoverImages,tr(S::HoverImages),31,129,320);
    checkbox(7,HoverText,tr(S::HoverText),31,160,320);
    checkbox(7,PreviewFade,tr(S::PreviewFade),31,191,320);
    label(7,tr(S::PreviewDelay),31,229,200);
    HWND delay=add(7,PreviewDelay,WC_COMBOBOXW,L"",WS_TABSTOP|CBS_DROPDOWN|WS_VSCROLL,233,223,119,205);
    SetWindowSubclass(delay,paintCombo,1,reinterpret_cast<DWORD_PTR>(this));
    for (auto preset:{L"200",L"350",L"500",L"750",L"1000"})
        SendMessageW(delay,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(preset));
    label(7,tr(S::PreviewClose),31,267,215);
    add(7,PreviewClose,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,233,263,119,27);
    label(7,tr(S::PreviewWidthOption),31,303,200);
    add(7,PreviewSize,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,233,299,119,27);
    label(7,tr(S::PreviewHelp),31,343,318,70);
    group(7,S::ScrollOptions,382,60,354,230);
    checkbox(7,SmoothScroll,tr(S::SmoothScroll),397,98,325);
    label(7,tr(S::ScrollSpeed),397,138,200);
    add(7,ScrollSpeed,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,602,133,116,27);
    label(7,tr(S::ScrollDuration),397,177,200);
    add(7,ScrollDuration,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,602,172,116,27);
    label(7,tr(S::ScrollHelp),397,216,323,60);

    group(7,S::ChooseBehavior,16,450,352,173);
    label(7,tr(S::MainSelection),31,486,320);
    combo(7,MainChoice,31,508,320,{tr(S::SelectOnly),tr(S::CopyOnly),tr(S::CopyPaste)});
    label(7,tr(S::CompactSelection),31,548,320);
    combo(7,CompactChoice,31,570,320,{tr(S::SelectOnly),tr(S::CopyOnly),tr(S::CopyPaste)});
    group(7,S::CompactWindow,382,309,354,314);
    checkbox(7,RememberSize,tr(S::RememberCompact),397,350,323);
    checkbox(7,LockSize,tr(S::LockCompact),397,384,323);
    label(7,tr(S::CompactPosition),397,425,323);
    combo(7,CompactAnchor,397,449,323,{tr(S::PositionAuto),tr(S::PositionCaret),tr(S::PositionMouse),
        tr(S::PositionLast),tr(S::PositionCorner)});
    add(7,ResetGeometry,WC_BUTTONW,tr(S::ResetCompactGeometry),WS_TABSTOP|BS_OWNERDRAW,397,503,323,32);
    label(7,tr(S::GeometryHelp),397,550,323,54);

    group(8,S::Updates,16,60,720,367);
    add(8,UpdateInfo,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,
        31,104,688,260);
    add(8,UpdateCheck,WC_BUTTONW,tr(S::CheckUpdates),WS_TABSTOP|BS_OWNERDRAW,31,379,190,31);
    add(8,UpdateDownload,WC_BUTTONW,tr(S::DownloadUpdate),WS_TABSTOP|BS_OWNERDRAW,228,379,170,31);
    add(8,UpdatePage,WC_BUTTONW,tr(S::OpenRelease),WS_TABSTOP|BS_OWNERDRAW,405,379,190,31);
    add(8,UpdateCancel,WC_BUTTONW,tr(S::Cancel),WS_TABSTOP|BS_OWNERDRAW,602,379,117,31);

    control(window,WC_BUTTONW,tr(S::Save),WS_TABSTOP | BS_OWNERDRAW,Confirm);
    control(window,WC_BUTTONW,tr(S::Apply),WS_TABSTOP | BS_OWNERDRAW,Apply);
    control(window,WC_BUTTONW,tr(S::Cancel),WS_TABSTOP | BS_OWNERDRAW,Cancel);
    fill();
}


void Options::layout() {
    RECT rect{};
    GetClientRect(window,&rect);
    const int width = MulDiv(rect.right,96,dpi), height = MulDiv(rect.bottom,96,dpi);
    if (width <= 0 || height <= 0) return;
    if (fontDpi != dpi) {
        if (font) DeleteObject(font);
        if (heading) DeleteObject(heading);
        font = uiFont(dpi);
        heading = uiFont(dpi,true,11);
        fontDpi = dpi;
        for (HWND child = GetWindow(window,GW_CHILD); child; child = GetWindow(child,GW_HWNDNEXT))
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
        updateTips();
    }
    int x = 16, y = 12;
    for (int id = SectionGeneral; id <= SectionUpdates; ++id) {
        HWND section = GetDlgItem(window,id);
        const int w = MulDiv(measureText(font,controlText(section)),96,dpi) + 15;
        if (x + w > width - 15 && x > 16) { x = 16; y += 37; }
        moveControl(window,id,x,y,w,31,dpi);
        InvalidateRect(section,nullptr,FALSE);
        x += w+6;
    }
    header = y+46;
    int bottom = 0;
    for (const auto& g : groups) if (g.page == selectedPage) bottom = std::max(bottom,static_cast<int>(g.bounds.bottom));
    const int maxScroll = std::max(0,bottom + header - 58 + 63 - height);
    scroll = std::clamp(scroll,0,maxScroll);
    SCROLLINFO bar{sizeof bar,SIF_RANGE | SIF_PAGE | SIF_POS};
    bar.nMax = maxScroll ? maxScroll+59 : 0;
    bar.nPage = 60;
    bar.nPos = scroll;
    SetScrollInfo(window,SB_VERT,&bar,TRUE);
    auto scale = [&](int v) { return MulDiv(v,width,752); };
    for (const auto& field : fields) {
        const int fy = field.y + header - 58 - scroll;
        wchar_t type[20]{};
        GetClassNameW(field.window,type,static_cast<int>(std::size(type)));
        const bool isCombo = lstrcmpiW(type,WC_COMBOBOXW)==0;
        const int actual = isCombo ? 29 : field.h;
        MoveWindow(field.window,MulDiv(scale(field.x),dpi,96),MulDiv(fy,dpi,96),
            MulDiv(scale(field.w),dpi,96),MulDiv(field.h,dpi,96),TRUE);
        const bool isTitle = GetDlgCtrlID(field.window) == -2;
        SendMessageW(field.window,WM_SETFONT,reinterpret_cast<WPARAM>(isTitle ? heading : font),FALSE);
        if (isCombo) {
            SendMessageW(field.window,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),MulDiv(23,dpi,96));
            SendMessageW(field.window,CB_SETITEMHEIGHT,0,MulDiv(26,dpi,96));
        }
        ShowWindow(field.window,field.page == selectedPage && fy >= header &&
                   fy + actual <= height-54 ? SW_SHOWNA : SW_HIDE);
    }
    moveControl(window,Confirm,width-356,height-43,108,31,dpi);
    moveControl(window,Apply,width-239,height-43,104,31,dpi);
    moveControl(window,Cancel,width-126,height-43,110,31,dpi);
    InvalidateRect(window,nullptr,TRUE);
}

void Options::fill() {
    loading = true;
    auto mark = [&](int id, bool value) { SendDlgItemMessageW(window, id, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0); };
    auto setIndex = [&](int id, int value) { SendDlgItemMessageW(window, id, CB_SETCURSEL, value, 0); };
    mark(Autorun, draft.autorun); mark(StartTray, draft.startTray); mark(CloseTray, draft.closeTray);
    mark(Notice, draft.notice); mark(CloseCopy, draft.closeAfterCopy);
    mark(RememberSize,draft.rememberCompactSize); mark(LockSize,draft.lockCompactSize);
    setIndex(MainChoice,draft.mainChoice); setIndex(CompactChoice,draft.compactChoice);
    setIndex(CompactAnchor,draft.compactPlacement);
    SetDlgItemTextW(window,ResetGeometry,tr(S::ResetCompactGeometry));
    mark(SuccessNotice, draft.successNotice);
    mark(Logging, draft.logging);
    mark(PreviewMaster,draft.previews); mark(HoverImages,draft.hoverImages); mark(HoverText,draft.hoverText);
    mark(PreviewFade,draft.previewFade); mark(SmoothScroll,draft.smoothScroll);
    for (auto [id,number]:{std::pair{PreviewDelay,draft.previewDelay},{PreviewClose,draft.previewClose},
             {PreviewSize,draft.previewSize},{ScrollSpeed,draft.scrollSpeed},{ScrollDuration,draft.scrollDuration}})
        SetDlgItemTextW(window,id,std::to_wstring(number).c_str());
    mark(Dismiss, draft.dismissOnBlur); mark(AutoImages, draft.images); mark(AutoText, draft.text);
    mark(Replace, draft.replaceWinV); mark(ClearCache, draft.clearCache);
    setIndex(Theme, draft.theme); setIndex(Mode, draft.automatic); setIndex(Preferred, draft.prefer);
    setIndex(Layout, draft.layout); setIndex(Duplicate, draft.duplicate); setIndex(Collision, draft.collision);
    setIndex(TimeFrom, !draft.copyTime);
    setIndex(LanguageBox, draft.uiLanguage);
    setIndex(LogLevelBox, draft.logLevel);
    const auto activeLog = inspectJournal();
    SetDlgItemTextW(window, LogFolder, draft.logFolder.empty() ? activeLog.folder.c_str() : draft.logFolder.c_str());
    SetDlgItemTextW(window, Folder, draft.folder.c_str());
    SetDlgItemTextW(window, Pattern, draft.pattern.c_str());
    SetDlgItemTextW(window, Cache, std::to_wstring(draft.cache).c_str());
    SetDlgItemTextW(window, Memory, draft.memory ? std::to_wstring(draft.memory).c_str() : tr(S::Unlimited));
    for (int i = 0; i < KeyCount; ++i) SetDlgItemTextW(window, KeyOpen + i, keyLabel(draft.keys[i]).c_str());
    loading = false;
    updateTree();
    memoryStats();
    if (selectedPage == 5) diagnostics();
    if (selectedPage == 8) updatePanel();
}
Settings Options::values() {
    auto v = draft;
    auto set = [&](int id) { return SendDlgItemMessageW(window, id, BM_GETCHECK, 0, 0) == BST_CHECKED; };
    auto selected = [&](int id) { return std::max(0, static_cast<int>(SendDlgItemMessageW(window, id, CB_GETCURSEL, 0, 0))); };
    auto get = [&](int id) { return controlText(GetDlgItem(window, id)); };
    auto integer = [&](int id, unsigned maximum) {
        auto value = get(id);
        if (id == Memory && value == tr(S::Unlimited)) return 0u;
        if (value.empty() || value.size() > 4 || value.find_first_not_of(L"0123456789") != value.npos)
            throw Error(tr(S::MemoryInteger));
        auto number = std::stoul(value);
        if (number > maximum) throw Error(tr(S::MemoryRange));
        return static_cast<unsigned>(number);
    };
    v.autorun = set(Autorun); v.startTray = set(StartTray); v.closeTray = set(CloseTray);
    v.notice = set(Notice); v.closeAfterCopy = set(CloseCopy);
    v.mainChoice=selected(MainChoice); v.compactChoice=selected(CompactChoice);
    v.clickCopy=v.mainChoice!=ChooseOnly;
    v.rememberCompactSize=set(RememberSize); v.lockCompactSize=set(LockSize);
    v.compactPlacement=selected(CompactAnchor);
    v.successNotice = set(SuccessNotice);
    v.logging = set(Logging);
    v.dismissOnBlur = set(Dismiss); v.images = set(AutoImages); v.text = set(AutoText);
    v.replaceWinV = set(Replace); v.clearCache = set(ClearCache);
    v.theme = selected(Theme); v.automatic = selected(Mode) == 1; v.prefer = selected(Preferred);
    v.layout = selected(Layout); v.duplicate = selected(Duplicate); v.collision = selected(Collision);
    v.copyTime = selected(TimeFrom) == 0;
    v.uiLanguage = selected(LanguageBox);
    v.logLevel = selected(LogLevelBox);
    v.folder = fs::path(get(Folder));
    v.pattern = get(Pattern);
    v.memory = integer(Memory, 4096);
    v.cache = integer(Cache, 256);
    auto uiValue=[&](int id,unsigned low,unsigned high) {
        auto raw=get(id);
        if (raw.empty() || raw.size()>4 || raw.find_first_not_of(L"0123456789")!=raw.npos)
            throw Error(tr(S::InterfaceRange));
        auto value=static_cast<unsigned>(std::stoul(raw));
        if (value<low || value>high) throw Error(tr(S::InterfaceRange));
        return value;
    };
    v.previews=set(PreviewMaster); v.hoverImages=set(HoverImages); v.hoverText=set(HoverText);
    v.previewFade=set(PreviewFade); v.smoothScroll=set(SmoothScroll);
    v.previewDelay=uiValue(PreviewDelay,0,5000); v.previewClose=uiValue(PreviewClose,0,2000);
    v.previewSize=uiValue(PreviewSize,280,1200); v.scrollSpeed=uiValue(ScrollSpeed,25,400);
    v.scrollDuration=uiValue(ScrollDuration,60,600);
    return v;
}
void Options::updateTree() {
    if (loading) return;
    try {
        auto preview = draft;
        preview.folder = fs::path(controlText(GetDlgItem(window, Folder)));
        preview.pattern = controlText(GetDlgItem(window, Pattern));
        preview.layout = std::max(0, static_cast<int>(SendDlgItemMessageW(window, Layout, CB_GETCURSEL, 0, 0)));
        if (!absoluteLocal(preview.folder)) throw Error(tr(S::AbsoluteLocalPath));
        SetDlgItemTextW(window, Tree, treePreview(preview).c_str());
    } catch (...) { SetDlgItemTextW(window, Tree, errorText().c_str()); }
}
void Options::memoryStats() {
    auto text = app.background() ? std::wstring(tr(S::WindowHidden)) :
        std::wstring(tr(S::WindowVisible));
    text += app.isPaused() ? tr(S::MemoryStatusPaused) : app.settings.automatic ?
        tr(S::MemoryStatusAuto) : tr(S::MemoryStatusManual);
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof memory};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory)) {
        auto mib = [](SIZE_T bytes) { return std::to_wstring(bytes / (1 << 20)) + tr(S::Megabytes); };
        text += tr(S::WorkingSetPrefix) + mib(memory.WorkingSetSize) + tr(S::PrivateBytesPrefix) + mib(memory.PrivateUsage)
            + tr(S::PeakWorkingSetPrefix) + mib(memory.PeakWorkingSetSize);
    }
    SetDlgItemTextW(window, Stats, text.c_str());
}
void Options::browse(bool logs) {
    ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)), tr(S::ChooseFolder));
    dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    dialog->SetTitle(tr(logs ? S::ChooseLogFolder : S::SaveFolderDialog));
    HRESULT result = dialog->Show(window);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return;
    check(result, tr(S::ChooseFolder));
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item), tr(S::ChooseFolder));
    wchar_t* location{};
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &location), tr(S::FolderPath));
    const auto free = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>(location, CoTaskMemFree);
    rejectRemote(location);
    SetDlgItemTextW(window, logs ? LogFolder : Folder, location);
    if (!logs) updateTree();
}
void Options::apply(bool close) {
    auto value = values();
    auto previous = language();
    std::wstring error;
    if (!app.applied(value, error)) throw Error(std::move(error));
    draft = app.settings;
    if (close) DestroyWindow(window);
    else {
        if (previous != language()) {
            loading = true;
            if (tips) DestroyWindow(tips);
            tips = nullptr;
            while (HWND child = GetWindow(window,GW_CHILD)) DestroyWindow(child);
            fields.clear();
            groups.clear();
            fontDpi = 0;
            SetWindowTextW(window,tr(S::SettingsTitle));
            build();
            layout();
            SetFocus(GetDlgItem(window,SectionGeneral+selectedPage));
        } else fill();
        paletteChanged();
    }
}
void Options::updatePanel() {
    SetDlgItemTextW(window,UpdateInfo,app.updateText().c_str());
    EnableWindow(GetDlgItem(window,UpdateCheck),app.updateConfigured()&&!app.updateRunning());
    EnableWindow(GetDlgItem(window,UpdateDownload),app.downloadAvailable());
    EnableWindow(GetDlgItem(window,UpdatePage),app.releaseAvailable()&&!app.updateRunning());
    EnableWindow(GetDlgItem(window,UpdateCancel),app.updateRunning());
}
void Options::diagnostics() {
    auto info = inspectJournal();
    auto summary = std::wstring(tr(S::LogFileCount)) + L"  " + std::to_wstring(info.files) + L"    ·    " +
        tr(S::LogTotalSize) + L"  " + std::to_wstring(info.bytes) + L" B";
    SetDlgItemTextW(window,LogDetails,summary.c_str());
    SetDlgItemTextW(window,DiagText,app.diagnosticInfo().c_str());
    if (draft.logFolder.empty() && app.settings.logFolder.empty()) {
        loading = true;
        SetDlgItemTextW(window,LogFolder,info.folder.c_str());
        loading = false;
    }
}
void Options::diagnosticCommand(int id) {
    if (id == LogBrowse) { browse(true); return; }
    if (id == LogDefault) {
        draft.logFolder.clear();
        loading = true;
        SetDlgItemTextW(window,LogFolder,defaultLogFolder().c_str());
        loading = false;
        return;
    }
    if (id == DiagCopy) {
        if (!app.copyDiagnostics(window)) throw Error(tr(S::DiagnosticsCopyFailed));
        MessageBoxW(window,tr(S::DiagnosticsCopied),tr(S::Diagnostics),MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (id == LogClear) {
        if (MessageBoxW(window,tr(S::ClearLogsConfirm),tr(S::Diagnostics),
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) clearJournal();
    } else if (id == LogOpenFolder) {
        auto folder = inspectJournal().folder;
        ensureLocalDirectory(folder);
        openFolder(folder);
    } else if (id == LogLatest) {
        auto folder = inspectJournal().folder;
        for (unsigned slot = 0; slot < logFiles; ++slot) {
            auto path = logFile(folder,slot);
            if (!isJournalFile(path)) continue;
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL)) <= 32)
                throw Error(tr(S::LogOpenFailed));
            return;
        }
        throw Error(tr(S::NoLogFile));
    }
    diagnostics();
}
LRESULT CALLBACK Options::capture(HWND field, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto& self = *reinterpret_cast<Options*>(data);
    if (msg == WM_GETDLGCODE && l) {
        const auto* key = reinterpret_cast<MSG*>(l);
        if (key->wParam != VK_TAB && key->wParam != VK_ESCAPE && key->wParam != VK_F4)
            return DLGC_WANTALLKEYS;
    }
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        UINT vk = static_cast<UINT>(w);
        if (vk == VK_TAB || vk == VK_ESCAPE || (vk == VK_F4 && GetKeyState(VK_MENU) < 0))
            return DefSubclassProc(field, msg, w, l);
        if (vk == VK_CONTROL || vk == VK_SHIFT || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;
        UINT mods = 0;
        if (GetKeyState(VK_CONTROL) < 0) mods |= MOD_CONTROL;
        if (GetKeyState(VK_MENU) < 0) mods |= MOD_ALT;
        if (GetKeyState(VK_SHIFT) < 0) mods |= MOD_SHIFT;
        if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= MOD_WIN;
        auto index = GetDlgCtrlID(field) - KeyOpen;
        if (mods && !(l & (1LL << 30))) {
            self.draft.keys[index] = {mods, vk};
            SetWindowTextW(field, keyLabel(self.draft.keys[index]).c_str());
        }
        return 0;
    }
    return DefSubclassProc(field, msg, w, l);
}
void Options::paletteChanged() {
    colors = Palette::resolve(app.settings.theme);
    if (paper) DeleteObject(paper);
    if (backdrop) DeleteObject(backdrop);
    paper = CreateSolidBrush(colors.paper);
    backdrop = CreateSolidBrush(colors.back);
    BOOL dark = GetRValue(colors.paper) < 128;
    DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof dark);
    SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
    updateTips();
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
}
void Options::paintButton(const DRAWITEMSTRUCT& item) {
    const int id = static_cast<int>(item.CtlID);
    const bool active = id == SectionGeneral + selectedPage;
    const bool primary = id == Confirm;
    const bool over = (item.itemState & ODS_SELECTED) || hovered(item.hwndItem);
    const bool helpButton = id >= HelpAutoRun && id <= HelpLog;
    const bool inGroup = helpButton || id == Browse || id == AppFolder || id == Reset ||
        (id >= LogBrowse && id <= DiagCopy) || (id>=UpdateCheck && id<=UpdateCancel);
    RECT r = item.rcItem;
    HDC dc = item.hDC;
    FillRect(dc, &r, inGroup ? paper : backdrop);
    auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    HGDIOBJ oldFont = SelectObject(dc, font);
    if (helpButton) {
        int i = MulDiv(20,dpi,96);
        InflateRect(&r,-(r.right-r.left-i)/2,-(r.bottom-r.top-i)/2);
    }
    SetDCBrushColor(dc, primary ? colors.accent : active ? colors.selected : over ? colors.hover : colors.paper);
    SetDCPenColor(dc, primary ? colors.accent : active ? colors.selected : colors.border);
    const int radius = MulDiv(helpButton ? 21 : 9, dpi, 96);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,radius,radius);
    COLORREF foreground = primary ? (GetRValue(colors.accent) < 50 ? RGB(255,255,255) : RGB(17,33,55)) :
                         active ? colors.accentText : colors.ink;
    std::optional<Glyph> glyph;
    if (helpButton) glyph=Glyph::Help;
    else if (id==Browse || id==LogBrowse || id==LogOpenFolder || id==AppFolder) glyph=Glyph::Folder;
    else if (id==Confirm) glyph=Glyph::Save;
    else if (id==UpdateCheck || id==UpdateDownload) glyph=Glyph::Download;
    if (glyph) {
        int size=MulDiv(15,dpi,96);
        int x=helpButton?(r.left+r.right-size)/2:r.left+MulDiv(8,dpi,96);
        drawIcon(dc,*glyph,x,(r.top+r.bottom-size)/2,size,foreground);
        if (!helpButton) r.left+=MulDiv(22,dpi,96);
    }
    if (!helpButton) putText(dc,controlText(item.hwndItem),r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,
        item.itemState & ODS_DISABLED ? colors.muted : foreground);
    if (item.itemState & ODS_FOCUS) {
        InflateRect(&r, -3, -3);
        DrawFocusRect(dc, &r);
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}
void Options::updateTips() {
    if (!tips) return;
    SendMessageW(tips,TTM_SETMAXTIPWIDTH,0,MulDiv(365,dpi,96));
    SendMessageW(tips,TTM_SETTIPBKCOLOR,colors.paper,0);
    SendMessageW(tips,TTM_SETTIPTEXTCOLOR,colors.ink,0);
    if (font) SendMessageW(tips,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
}
void Options::paintComboItem(const DRAWITEMSTRUCT& item) {
    auto dc = item.hDC;
    auto rect = item.rcItem;
    const bool selected = (item.itemState & ODS_SELECTED) && !(item.itemState & ODS_COMBOBOXEDIT);
    cs::fill(dc,rect,selected ? colors.selected : colors.paper);
    if (item.itemID == static_cast<UINT>(-1)) return;
    const auto size = SendMessageW(item.hwndItem,CB_GETLBTEXTLEN,item.itemID,0);
    if (size < 0) return;
    std::wstring text(static_cast<size_t>(size)+1,L'\0');
    SendMessageW(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(text.data()));
    text.resize(static_cast<size_t>(size));
    rect.left += MulDiv(6,dpi,96);
    rect.right -= MulDiv(4,dpi,96);
    auto previous = SelectObject(dc,font);
    putText(dc,text,rect,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,selected ? colors.accentText : colors.ink);
    SelectObject(dc,previous);
    if ((item.itemState & ODS_FOCUS) && selected) DrawFocusRect(dc,&rect);
}
LRESULT CALLBACK Options::paintCombo(HWND child, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    auto result = DefSubclassProc(child,msg,w,l);
    if (msg == WM_NCDESTROY) { RemoveWindowSubclass(child,paintCombo,id); return result; }
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT) return result;
    auto& self = *reinterpret_cast<Options*>(data);
    COMBOBOXINFO info{sizeof info};
    if (!GetComboBoxInfo(child,&info)) return result;
    HDC dc = msg == WM_PAINT ? GetDC(child) : reinterpret_cast<HDC>(w);
    if (!dc) return result;
    auto arrow = info.rcButton;
    cs::fill(dc,arrow,self.colors.paper);
    const int size = MulDiv(14,self.dpi,96);
    drawIcon(dc,Glyph::Down,(arrow.left+arrow.right-size)/2,(arrow.top+arrow.bottom-size)/2,size,self.colors.muted);
    RECT bounds{};
    GetClientRect(child,&bounds);
    if (bounds.bottom > arrow.bottom+5) bounds.bottom = arrow.bottom+3;
    auto pen = SelectObject(dc,GetStockObject(DC_PEN));
    auto brush = SelectObject(dc,GetStockObject(NULL_BRUSH));
    SetDCPenColor(dc,GetFocus() == child ? self.colors.accent : self.colors.border);
    Rectangle(dc,bounds.left,bounds.top,bounds.right,bounds.bottom);
    SelectObject(dc,brush);
    SelectObject(dc,pen);
    if (msg == WM_PAINT) ReleaseDC(child,dc);
    return result;
}
LRESULT CALLBACK Options::paintCheckbox(HWND child, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (msg != WM_PAINT && msg != WM_PRINTCLIENT) return DefSubclassProc(child, msg, w, l);
    auto& self = *reinterpret_cast<Options*>(data);
    PAINTSTRUCT paint{};
    auto dc = msg == WM_PAINT ? BeginPaint(child, &paint) : reinterpret_cast<HDC>(w);
    RECT bounds{};
    GetClientRect(child, &bounds);
    const auto scale = [&self](int value) { return MulDiv(value, self.dpi, 96); };
    FillRect(dc, &bounds, self.paper);
    bool checked = SendMessageW(child, BM_GETCHECK, 0, 0) == BST_CHECKED;
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    auto oldFont = SelectObject(dc, self.font);
    int y = (bounds.bottom - scale(17)) / 2;
    SetDCBrushColor(dc, checked ? self.colors.accent : self.colors.paper);
    SetDCPenColor(dc, checked ? self.colors.accent : self.colors.muted);
    RoundRect(dc, 0, y, scale(17), y + scale(17), scale(5), scale(5));
    if (checked) {
        SetDCPenColor(dc, GetRValue(self.colors.accent) < 50 ? RGB(255,255,255) : RGB(17,33,55));
        MoveToEx(dc, scale(4), y + scale(9), nullptr);
        LineTo(dc, scale(7), y + scale(12));
        LineTo(dc, scale(13), y + scale(5));
    }
    bounds.left = scale(25);
    auto label = controlText(child);
    RECT textArea = bounds;
    DrawTextW(dc,label.c_str(),static_cast<int>(label.size()),&textArea,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
    bounds.top += std::max<LONG>(0,(bounds.bottom-(textArea.bottom-textArea.top))/2);
    putText(dc,label,bounds,DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS,self.colors.ink);
    if (GetFocus() == child) DrawFocusRect(dc, &bounds);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    if (msg == WM_PAINT) EndPaint(child, &paint);
    return 0;
}
LRESULT Options::dispatch(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_CREATE:
        dpi = GetDpiForWindow(window);
        paletteChanged();
        build();
        layout();
        return 0;
    case WM_APP+30: updatePanel(); return 0;
    case WM_SIZE: if (GetDlgItem(window, SectionGeneral)) layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto size = reinterpret_cast<MINMAXINFO*>(l);
        MONITORINFO monitor{sizeof monitor};
        const bool known = GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor) != FALSE;
        size->ptMinTrackSize = {std::min<LONG>(MulDiv(650,dpi,96),
                known ? monitor.rcWork.right-monitor.rcWork.left : LONG_MAX),
            std::min<LONG>(MulDiv(355,dpi,96),known ? monitor.rcWork.bottom-monitor.rcWork.top : LONG_MAX)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi = HIWORD(w);
        const auto& r = *reinterpret_cast<RECT*>(l);
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_VSCROLL: {
        SCROLLINFO info{sizeof info, SIF_ALL};
        GetScrollInfo(window, SB_VERT, &info);
        switch (LOWORD(w)) {
        case SB_LINEUP: scroll -= 24; break;
        case SB_LINEDOWN: scroll += 24; break;
        case SB_PAGEUP: scroll -= 68; break;
        case SB_PAGEDOWN: scroll += 68; break;
        case SB_THUMBTRACK: scroll = info.nTrackPos; break;
        default: return 0;
        }
        layout();
        return 0;
    }
    case WM_MOUSEWHEEL: scroll -= GET_WHEEL_DELTA_WPARAM(w) / 4; layout(); return 0;
    case WM_KEYDOWN:
        if (w == VK_PRIOR || w == VK_NEXT) { scroll += w == VK_PRIOR ? -70 : 70; layout(); return 0; }
        break;
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: paletteChanged(); return 0;
    case WM_PRINTCLIENT: case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(window, &rect);
        HDC dc = reinterpret_cast<HDC>(w);
        FillRect(dc, &rect, backdrop);
        const LONG footer = rect.bottom-MulDiv(52,dpi,96);
        cs::fill(dc,{0,footer,rect.right,footer+1},colors.border);
        const auto scaledX = [&](LONG pos) { return MulDiv(pos,rect.right,752); };
        const auto scaledY = [&](LONG pos) { return MulDiv(pos+header-58-scroll,dpi,96); };
        int clip = SaveDC(dc);
        if (clip) {
            IntersectClipRect(dc,0,MulDiv(header,dpi,96),rect.right,footer);
            for (const auto& g : groups) if (g.page == selectedPage) {
                const LONG top = scaledY(g.bounds.top), bottom = scaledY(g.bounds.bottom);
                const int contentTop = MulDiv(header,dpi,96);
                if (top < contentTop && bottom - contentTop < MulDiv(48,dpi,96)) continue;
                rounded(dc,{scaledX(g.bounds.left),top,scaledX(g.bounds.right),bottom},
                        MulDiv(13,dpi,96),colors.paper,colors.border);
            }
            RestoreDC(dc,clip);
        }
        return 1;
    }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        auto dc = reinterpret_cast<HDC>(w);
        SetTextColor(dc, colors.ink);
        SetBkColor(dc, colors.paper);
        return reinterpret_cast<LRESULT>(paper);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (item.CtlType == ODT_COMBOBOX) paintComboItem(item);
        else paintButton(item);
        return TRUE;
    }
    case WM_MEASUREITEM: {
        auto item = reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (item->CtlType == ODT_COMBOBOX) { item->itemHeight = MulDiv(25,dpi,96); return TRUE; }
        break;
    }
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE || HIWORD(w) == CBN_SELCHANGE) {
            if (LOWORD(w) == Folder || LOWORD(w) == Pattern || LOWORD(w) == Layout) updateTree();
            if (LOWORD(w) == LogFolder && !loading)
                draft.logFolder = controlText(GetDlgItem(window,LogFolder));
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED) {
            if (LOWORD(w) >= SectionGeneral && LOWORD(w) <= SectionUpdates) {
                selectedPage = LOWORD(w) - SectionGeneral;
                scroll = 0;
                layout();
                if (selectedPage == 4) memoryStats();
                if (selectedPage == 5) diagnostics();
                if (selectedPage == 8) updatePanel();
                return 0;
            }
            switch (LOWORD(w)) {
            case IDOK: case Confirm: apply(true); return 0;
            case IDCANCEL: case Cancel: DestroyWindow(window); return 0;
            case Apply: apply(false); return 0;
            case Browse: browse(); return 0;
            case UpdateCheck: app.checkUpdates(); updatePanel(); return 0;
            case UpdateDownload: app.downloadUpdate(); updatePanel(); return 0;
            case UpdatePage: app.openRelease(); return 0;
            case UpdateCancel: app.cancelUpdates(); return 0;
            case ResetGeometry:
                draft.compactWidth=520; draft.compactHeight=462;
                draft.compactPosition=false;
                SetDlgItemTextW(window,ResetGeometry,tr(S::ResetPending));
                InvalidateRect(GetDlgItem(window,ResetGeometry),nullptr,FALSE);
                return 0;
            case Reset: draft = Settings::defaults(); fill(); return 0;
            case AppFolder: openFolder(fs::path(modulePath()).parent_path()); return 0;
            case LogBrowse: case LogDefault: case LogLatest: case LogOpenFolder:
            case LogClear: case DiagRefresh: case DiagCopy: diagnosticCommand(LOWORD(w)); return 0;
            default:
                for (const auto& h : help) if (h.id == LOWORD(w)) {
                    MessageBoxW(window, tr(h.text), tr(S::HelpTitle), MB_OK | MB_ICONINFORMATION);
                    return 0;
                }
            }
        }
        return 0;
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_DESTROY: PostMessageW(owner, settingsGone, 0, 0); return 0;
    default: break;
    }
    return DefWindowProcW(window,msg,w,l);
}
LRESULT CALLBACK Options::procedure(HWND window, UINT msg, WPARAM w, LPARAM l) {
    auto state = reinterpret_cast<Options*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto keeper = static_cast<std::unique_ptr<Options>*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        state = keeper->release();
        state->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return DefWindowProcW(window, msg, w, l);
    if (msg == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        delete state;
        return DefWindowProcW(window, msg, w, l);
    }
    try { return state->dispatch(msg, w, l); }
    catch (...) {
        journalEvent(LogLevel::Warn,"SettingsUI","Settings action failed");
        MessageBoxW(window, errorText().c_str(), tr(S::SettingsErrorTitle), MB_OK | MB_ICONWARNING);
        return msg == WM_CREATE ? -1 : 0;
    }
}
HWND Options::create(HWND owner, App& app) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = procedure;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"ClipboardSaver.Settings";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(cls.hInstance, MAKEINTRESOURCEW(resourceIcon));
    RegisterClassW(&cls);
    auto state = std::make_unique<Options>(owner, app);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(IsWindowVisible(owner) ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST) :
        MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
    UINT dpi = IsWindowVisible(owner) ? GetDpiForWindow(owner) : GetDpiForSystem();
    RECT bounds{0, 0, MulDiv(752, dpi, 96), MulDiv(581, dpi, 96)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX |
        WS_CLIPCHILDREN | WS_VSCROLL;
    AdjustWindowRectExForDpi(&bounds, style, FALSE, WS_EX_CONTROLPARENT, dpi);
    auto width = std::min(bounds.right - bounds.left, monitor.rcWork.right - monitor.rcWork.left);
    auto height = std::min(bounds.bottom - bounds.top, monitor.rcWork.bottom - monitor.rcWork.top);
    int x = monitor.rcWork.left + std::max(0L, (monitor.rcWork.right - monitor.rcWork.left - width) / 2);
    int y = monitor.rcWork.top + std::max(0L, (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2);
    auto window = CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, tr(S::SettingsTitle),
        style, x, y, width, height, owner, nullptr, cls.hInstance, &state);
    if (window) {
        #ifdef CS_UI_FIXTURE
        SetWindowPos(window, nullptr, -30000, -30000, 0, 0, SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        #else
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
        SetFocus(GetDlgItem(window, SectionGeneral));
        #endif
    }
    return window;
}
}
HWND createSettings(HWND owner, App& app) { return Options::create(owner, app); }
}
