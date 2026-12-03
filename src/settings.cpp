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
    SectionGeneral = 500, SectionModes, SectionKeys, SectionSaving, SectionMemory, SectionDiagnostics, SectionAbout, SectionPreview, SectionUpdates, SectionMaintenance,
    PreviewMaster=600, HoverImages, HoverText, PreviewDelay, PreviewClose, PreviewSize, PreviewFade,
    SmoothScroll, ScrollSpeed, ScrollDuration, UpdateInfo, UpdateCheck, UpdateDownload, UpdatePage, UpdateCancel, MainChoice, CompactChoice, RememberSize, LockSize, CompactAnchor, ResetGeometry,
    SettingsBar=670, KeyReset=680, KeyOff=690, KeyStatus=700, NameDate=710, NameTime, NameMillis, NameType, NameNumber, NameDefault, NameSample, NameSuggestions,
    WizardAgain=740, WizardShortcut=743, WizardSkip, UpdateInstall, UpdateFolder,
    PresetRegular=750, PresetScreens, PresetCustom, ShortcutStandard, ShortcutReplace, ShortcutAlternate,
    ShortcutCustom, SaveManual, SaveAutomatic, WizardEditKey, WizardWarning,
    MaintainClear=770, MaintainReset, MaintainKeep, MaintainPurge, MaintainSize, MaintainNote, MaintainKeepHelp, MaintainPurgeHelp
};
constexpr int wizardWidth=1048, wizardHeight=740, wizardHeader=68, wizardBottom=675;
enum WizardSurface : UINT_PTR { WizardPanel=1, WizardBackdrop, WizardAlert };
constexpr S presetDescriptions[]{S::SetupRegularDetail,S::SetupScreensDetail,S::SetupCustomDetail};
constexpr Glyph presetIcons[]{Glyph::Clipboard,Glyph::Image,Glyph::Settings};
struct Field {
    HWND window;
    int page,x,y,w,h;
    bool combo,title;
    RECT placed{};
    UINT placedDpi{};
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
    HWND owner,window{},tips{}, track{},suggestions{},recordField{};
    UINT dpi = 96;
    int scroll=0, selectedPage=0, header=58;
    int pageWidth{},pageBottom{},pageExtent{},maxScroll{};
    UINT fontDpi{};
    HFONT font{}, heading{}, wizardTitle{}, wizardButtonFont{};
    HBRUSH paper{},backdrop{},recordBrush{};
    COLORREF recordColor{};
    int tabWidths[SectionMaintenance-SectionGeneral+1]{};
    std::vector<unsigned> offered;
    DWORD fragmentStart{}, fragmentEnd{};
    Palette colors{};
    std::vector<Field> fields;
    std::vector<Group> groups;
    Settings draft;
    bool loading = false;
    const bool wizard;
#ifdef CS_UI_FIXTURE
    struct Timing {
        unsigned calls{};
        LONGLONG ticks{};
        struct Sample {
            Timing& timing;
            LARGE_INTEGER begin{};
            explicit Sample(Timing& timing) : timing(timing) { QueryPerformanceCounter(&begin); }
            ~Sample() {
                LARGE_INTEGER end{};
                QueryPerformanceCounter(&end);
                timing.ticks+=end.QuadPart-begin.QuadPart;
                ++timing.calls;
            }
        };
        LRESULT microseconds() const {
            LARGE_INTEGER f{};
            QueryPerformanceFrequency(&f);
            return ticks*1000000/f.QuadPart;
        }
    } layoutTiming,paintTiming;
    std::optional<bool> fixtureMaintenanceConsent;
    static inline HHOOK redrawHook{};
    static inline HWND observedOptions{};
    static inline unsigned childPaints{},childErases{};
    static LRESULT CALLBACK countRedraw(int code,WPARAM w,LPARAM l) {
        if (code==HC_ACTION) {
            const auto& event=*reinterpret_cast<CWPSTRUCT*>(l);
            if ((event.message==WM_PAINT || event.message==WM_ERASEBKGND) &&
                GetParent(event.hwnd)==observedOptions) {
                if (event.message==WM_PAINT) ++childPaints;
                else ++childErases;
            }
        }
        return CallNextHookEx(redrawHook,code,w,l);
    }
#endif

    void build();
    void buildWizard();
    void updateWizardHistory();
    void wizardChoice(int id, S text, int x, int y, int width, int height, bool first=false);
    void selectWizardChoice(int first,int last,int selected);
    int selectedWizardChoice(int first,int last) const;
    void syncWizard();
    void setWizardPreset(int preset);
    void finishWizard(bool skip);
    void layout();
    void placePage(ChildLayout& batch);
    void updateScrollRange();
    void updatePage(int position,bool pageChanged=false);
    void fill();
    void updateTree();
    void showSuggestions(bool verifyFocus=true);
    void hideSuggestions();
    void insertName(unsigned token,bool completion=false);
    void beginRecord(HWND field);
    void endRecord();
    bool input(const MSG& msg);
    void paintPage(HDC dc);
    void paintWizardHotkey(const DRAWITEMSTRUCT&);
    COLORREF wizardAlertColor() const;
    COLORREF wizardAlertBackground() const;
    void memoryStats();
    Settings values();
    void browse(bool logs = false);
    void diagnostics();
    void diagnosticCommand(int id);
    void group(int page, S title, int x, int y, int width, int height);
    void updateTips();
    void updatePanel();
    void maintenanceInfo();
    void maintenanceCommand(int id);
    void paintComboItem(const DRAWITEMSTRUCT&);
    static LRESULT CALLBACK paintCombo(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void paletteChanged();
    void paintButton(const DRAWITEMSTRUCT&);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK patternProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    static LRESULT CALLBACK suggestionProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    static LRESULT CALLBACK capture(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK paintCheckbox(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    static LRESULT CALLBACK paintWizardLabel(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    HWND add(int page, int id, const wchar_t* cls, const wchar_t* label, DWORD style, int x, int y, int w, int h);
    void label(int page, const wchar_t* text, int x, int y, int w = 330, int h = 20);
    void checkbox(int page, int id, const wchar_t* text, int x, int y, int w = 378);
    void combo(int page, int id, int x, int y, int w, std::initializer_list<const wchar_t*> options);
    void hint(int page, int id, int x, int y);
    void apply(bool close);
public:
    Options(HWND parent, App& app,bool wizard) : app(app), owner(parent), draft(app.settings),wizard(wizard) {}
    ~Options() {
        if (font) DeleteObject(font);
        if (heading) DeleteObject(heading);
        if (wizardTitle) DeleteObject(wizardTitle);
        if (wizardButtonFont) DeleteObject(wizardButtonFont);
        if (paper) DeleteObject(paper);
        if (backdrop) DeleteObject(backdrop);
        if (recordBrush) DeleteObject(recordBrush);
    }
    static HWND create(HWND owner,App& app,bool wizard);
    static bool handleInput(HWND hwnd,const MSG& msg);
};

HWND Options::add(int page, int id, const wchar_t* cls, const wchar_t* labelText, DWORD style, int x, int y, int w, int h) {
    const bool combo=lstrcmpiW(cls,WC_COMBOBOXW)==0;
    HWND child=control(window,cls,labelText,style|WS_CLIPSIBLINGS|(combo?WS_CLIPCHILDREN:0),id);
    fields.push_back({child,page,x,y,w,h,combo,id==-2});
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
    const int titleSpace=title==S::FolderStructure?55:30;
    add(page,-2,WC_STATICW,tr(title),SS_LEFT,x+15,y+12,width-titleSpace,22);
}
void Options::build() {
    constexpr S sections[]{S::General,S::Modes,S::Shortcuts,S::Saving,S::Performance,S::Diagnostics,S::About,S::PreviewSettings,S::Updates,S::Maintenance};
    for (int i=0;i<static_cast<int>(std::size(sections));++i)
        control(window, WC_BUTTONW, tr(sections[i]), WS_TABSTOP | BS_OWNERDRAW, SectionGeneral + i);
    tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX |
        TTS_NOANIMATE | TTS_NOFADE,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, window, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetWindowTheme(tips, L"", L"");
    updateTips();
    track=control(window,WC_SCROLLBARW,L"",SBS_VERT|WS_TABSTOP,SettingsBar);
    styleScrollbar(track,colors);
    suggestions=control(window,WC_LISTBOXW,L"",LBS_NOTIFY|LBS_HASSTRINGS|LBS_OWNERDRAWFIXED|LBS_NOINTEGRALHEIGHT|WS_BORDER|WS_CLIPSIBLINGS,NameSuggestions);
    SetWindowSubclass(suggestions,suggestionProc,1,reinterpret_cast<DWORD_PTR>(this));
    ShowWindow(suggestions,SW_HIDE);
    tabWidths[0]=0;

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

    group(2,S::Shortcuts,16,60,720,264);
    label(2, tr(S::ShortcutInstruction), 31, 99, 675);
    const wchar_t* keyNames[]{tr(S::OpenCompact), tr(S::SaveSelected), tr(S::QuickSave), tr(S::TogglePause)};
    for (int i = 0; i < KeyCount; ++i) {
        const int y = 134 + i * 40;
        label(2,keyNames[i],31,y+5,326);
        auto child = add(2, KeyOpen+i, WC_EDITW, L"", WS_BORDER | WS_TABSTOP | ES_READONLY | ES_CENTER,
                         364,y,169,29);
        SetWindowSubclass(child,capture,1,reinterpret_cast<DWORD_PTR>(this));
        add(2,KeyReset+i,WC_BUTTONW,tr(S::KeyReset),WS_TABSTOP|BS_OWNERDRAW,541,y,84,29);
        if (i!=OpenKey) add(2,KeyOff+i,WC_BUTTONW,tr(S::KeyDisable),WS_TABSTOP|BS_OWNERDRAW,633,y,87,29);
    }
    add(2,KeyStatus,WC_STATICW,L"",SS_LEFT|SS_ENDELLIPSIS,31,294,685,21);
    group(2,S::CompactWindow,16,336,720,90);
    checkbox(2, Replace, tr(S::ReplaceWinV), 31,379,622);
    hint(2, HelpWin, 689,379);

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
    group(3,S::ExportOptions,382,160,354,489);
    label(3, tr(S::FilenamePattern), 397,203,268);
    hint(3, HelpPattern, 696,199);
    auto pattern = add(3, Pattern, WC_EDITW,L"",WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,397,228,323,28);
    SendMessageW(pattern,EM_SETLIMITTEXT,160,0);
    SetWindowSubclass(pattern,patternProc,1,reinterpret_cast<DWORD_PTR>(this));
    constexpr S buttons[]{S::NameDate,S::NameTime,S::NameMillis,S::NameType,S::NameNumber,S::NameReset};
    for (int i=0;i<6;++i) {
        const int x=i==5?598:397+(i%3)*108;
        add(3,NameDate+i,WC_BUTTONW,tr(buttons[i]),WS_TABSTOP|BS_OWNERDRAW,x,265+(i/3)*32,
            i==5?122:i==4?89:i==3?99:104,27);
    }
    label(3,tr(S::NamePreview),397,335,323);
    add(3,NameSample,WC_STATICW,L"",SS_LEFT,397,358,323,76);
    label(3,tr(S::Duplicates),397,453,264);
    hint(3,HelpDuplicate,696,449);
    combo(3,Duplicate,397,478,323,{tr(S::DedupOff),tr(S::DedupConsecutive),tr(S::DedupAny)});
    label(3,tr(S::NameCollision),397,529,314);
    combo(3,Collision,397,554,323,{tr(S::UniqueSuffix),tr(S::AbortSave)});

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
    checkbox(5,Logging,tr(S::LogEnabled),31,101,270);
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

    group(6,S::About,16,60,720,298);
    auto versionLabel = std::wstring(tr(S::AppTitle)) + L" " + version + L" · x64";
    label(6,versionLabel.c_str(),31,102,675);
    label(6,tr(S::AboutDescription),31,136,670,53);
    label(6,tr(S::Executable),31,194,675);
    add(6,Module,WC_EDITW,modulePath().c_str(),WS_BORDER | WS_TABSTOP | ES_READONLY | ES_AUTOHSCROLL,
        31,218,688,29);
    add(6,AppFolder,WC_BUTTONW,tr(S::OpenAppFolder),WS_TABSTOP | BS_OWNERDRAW,31,261,280,33);
    add(6,Reset,WC_BUTTONW,tr(S::ResetDefaults),WS_TABSTOP | BS_OWNERDRAW,322,261,397,33);
    add(6,WizardAgain,WC_BUTTONW,tr(S::SetupAgain),WS_TABSTOP|BS_OWNERDRAW,31,309,688,31);


    group(7,S::PreviewSettings,16,60,352,369);
    checkbox(7,PreviewMaster,tr(S::EnablePreview),31,98,320);
    checkbox(7,HoverImages,tr(S::HoverImages),31,129,320);
    checkbox(7,HoverText,tr(S::HoverText),31,160,320);
    checkbox(7,PreviewFade,tr(S::PreviewFade),31,191,320);
    label(7,tr(S::PreviewDelay),31,229,192);
    HWND delay=add(7,PreviewDelay,WC_COMBOBOXW,L"",WS_TABSTOP|CBS_DROPDOWN|WS_VSCROLL,233,223,119,205);
    SetWindowSubclass(delay,paintCombo,1,reinterpret_cast<DWORD_PTR>(this));
    for (auto preset:{L"200",L"350",L"500",L"750",L"1000"})
        SendMessageW(delay,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(preset));
    label(7,tr(S::PreviewClose),31,267,192);
    add(7,PreviewClose,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,233,263,119,27);
    label(7,tr(S::PreviewWidthOption),31,303,192);
    add(7,PreviewSize,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,233,299,119,27);
    label(7,tr(S::PreviewHelp),31,343,318,70);
    group(7,S::ScrollOptions,382,60,354,230);
    checkbox(7,SmoothScroll,tr(S::SmoothScroll),397,98,325);
    label(7,tr(S::ScrollSpeed),397,138,196);
    add(7,ScrollSpeed,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|ES_NUMBER,602,133,116,27);
    label(7,tr(S::ScrollDuration),397,177,196);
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

    group(8,S::Updates,16,60,720,415);
    add(8,UpdateInfo,WC_EDITW,L"",WS_BORDER|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,
        31,104,688,260);
    add(8,UpdateCheck,WC_BUTTONW,tr(S::CheckUpdates),WS_TABSTOP|BS_OWNERDRAW,31,379,190,31);
    add(8,UpdateDownload,WC_BUTTONW,tr(S::DownloadUpdate),WS_TABSTOP|BS_OWNERDRAW,228,379,170,31);
    add(8,UpdatePage,WC_BUTTONW,tr(S::OpenRelease),WS_TABSTOP|BS_OWNERDRAW,405,379,190,31);
    add(8,UpdateCancel,WC_BUTTONW,tr(S::Cancel),WS_TABSTOP|BS_OWNERDRAW,602,379,117,31);
    add(8,UpdateInstall,WC_BUTTONW,tr(S::UpdateInstall),WS_TABSTOP|BS_OWNERDRAW,31,426,222,31);
    add(8,UpdateFolder,WC_BUTTONW,tr(S::UpdateFolder),WS_TABSTOP|BS_OWNERDRAW,263,426,222,31);

    group(9,S::MaintenanceCache,16,60,352,152);
    label(9,tr(S::MaintenanceCacheHelp),31,100,321,43);
    add(9,MaintainSize,WC_STATICW,L"",SS_LEFT,31,144,321,20);
    add(9,MaintainClear,WC_BUTTONW,tr(S::MaintenanceClear),WS_TABSTOP|BS_OWNERDRAW,31,171,321,29);
    group(9,S::MaintenanceDefaults,384,60,352,152);
    label(9,tr(S::MaintenanceDefaultsHelp),399,100,321,60);
    add(9,MaintainReset,WC_BUTTONW,tr(S::MaintenanceReset),WS_TABSTOP|BS_OWNERDRAW,399,171,321,29);
    group(9,S::MaintenanceKeepTitle,16,224,352,152);
    add(9,MaintainKeepHelp,WC_STATICW,L"",SS_LEFT,31,264,321,60);
    add(9,MaintainKeep,WC_BUTTONW,tr(S::MaintenanceKeep),WS_TABSTOP|BS_OWNERDRAW,31,335,321,29);
    group(9,S::MaintenancePurge,384,224,352,152);
    add(9,MaintainPurgeHelp,WC_STATICW,L"",SS_LEFT,399,264,321,60);
    add(9,MaintainPurge,WC_BUTTONW,tr(S::MaintenancePurge),WS_TABSTOP|BS_OWNERDRAW,399,335,321,29);
    add(9,MaintainNote,WC_STATICW,L"",SS_LEFT,31,390,688,24);

    control(window,WC_BUTTONW,tr(S::Save),WS_TABSTOP | BS_OWNERDRAW,Confirm);
    control(window,WC_BUTTONW,tr(S::Apply),WS_TABSTOP | BS_OWNERDRAW,Apply);
    control(window,WC_BUTTONW,tr(S::Cancel),WS_TABSTOP | BS_OWNERDRAW,Cancel);
    fill();
}

void Options::wizardChoice(int id,S text,int x,int y,int width,int height,bool first) {
    auto child=add(0,id,WC_BUTTONW,tr(text),BS_AUTORADIOBUTTON|(first?WS_GROUP|WS_TABSTOP:0),
                   x,y,width,height);
    SetWindowSubclass(child,paintCheckbox,1,reinterpret_cast<DWORD_PTR>(this));
    if (id>=PresetRegular && id<=PresetCustom) trackHover(child);
}
void Options::selectWizardChoice(int first,int last,int selected) {
    for (int id=first;id<=last;++id) {
        const UINT state=id==selected?BST_CHECKED:BST_UNCHECKED;
        if (IsDlgButtonChecked(window,id)==state) continue;
        const auto child=GetDlgItem(window,id);
        SendMessageW(child,BM_SETCHECK,state,0);
        InvalidateRect(child,nullptr,FALSE);
    }
}
int Options::selectedWizardChoice(int first,int last) const {
    for (int id=first;id<=last;++id) if (IsDlgButtonChecked(window,id)==BST_CHECKED) return id;
    return first;
}
void Options::buildWizard() {
    track=control(window,WC_SCROLLBARW,L"",SBS_VERT|WS_TABSTOP,SettingsBar);
    styleScrollbar(track,colors);
    const auto wizardLabel=[&](int id,const wchar_t* text,int x,int y,int w,int h,WizardSurface surface) {
        auto child=add(0,id,WC_STATICW,text,SS_LEFT,x,y,w,h);
        SetWindowSubclass(child,paintWizardLabel,surface,reinterpret_cast<DWORD_PTR>(this));
    };
    const auto title=[&](S text,int x,int y,int w,WizardSurface surface=WizardPanel) {
        wizardLabel(-2,tr(text),x,y,w,21,surface);
    };
    const auto caption=[&](S text,int x,int y,int w,int h=21,WizardSurface surface=WizardPanel) {
        wizardLabel(-3,tr(text),x,y,w,h,surface);
    };

    title(S::SetupPreset,38,76,634,WizardBackdrop);
    caption(S::SetupPresetDetail,38,98,634,21,WizardBackdrop);
    wizardChoice(PresetRegular,S::SetupRegular,38,123,211,69,true);
    wizardChoice(PresetScreens,S::SetupScreens,260,123,208,69);
    wizardChoice(PresetCustom,S::SetupCustom,479,123,208,69);

    groups.push_back({0,{38,206,687,370}});
    title(S::SetupKeys,54,213,615);
    caption(S::SetupKeysDetail,54,236,615,18);
    wizardChoice(ShortcutStandard,S::SetupStandardKey,56,255,612,24,true);
    wizardChoice(ShortcutReplace,S::SetupReplaceKey,56,279,612,24);
    wizardChoice(ShortcutAlternate,S::SetupAlternateKey,56,303,612,24);
    wizardChoice(ShortcutCustom,S::SetupOwnKey,56,327,162,28);
    auto captureField=add(0,KeyOpen,WC_EDITW,L"",WS_GROUP|WS_TABSTOP|ES_READONLY|ES_AUTOHSCROLL,222,332,174,19);
    SetWindowSubclass(captureField,capture,1,reinterpret_cast<DWORD_PTR>(this));
    add(0,WizardEditKey,WC_BUTTONW,tr(S::SetupEditKey),WS_TABSTOP|BS_OWNERDRAW,401,328,37,26);
    wizardLabel(KeyStatus,L"",56,355,612,14,WizardPanel);

    groups.push_back({0,{38,382,687,562}});
    title(S::SetupSaving,54,389,615);
    caption(S::SetupSavingDetail,54,412,615,18);
    wizardChoice(SaveManual,S::SetupManual,56,432,612,25,true);
    wizardChoice(SaveAutomatic,S::SetupAutomatic,56,457,612,25);
    auto imageChoice=add(0,AutoImages,WC_BUTTONW,tr(S::SetupImages),WS_GROUP|WS_TABSTOP|BS_AUTOCHECKBOX,90,484,176,24);
    SetWindowSubclass(imageChoice,paintCheckbox,1,reinterpret_cast<DWORD_PTR>(this));
    checkbox(0,AutoText,tr(S::SetupText),90,510,176);
    wizardLabel(WizardWarning,tr(S::TextWarning),337,487,324,68,WizardAlert);

    title(S::SetupFolder,49,572,625,WizardBackdrop);
    add(0,Folder,WC_EDITW,draft.folder.c_str(),WS_TABSTOP|ES_AUTOHSCROLL,85,600,548,20);
    add(0,Browse,WC_BUTTONW,tr(S::Browse),WS_TABSTOP|BS_OWNERDRAW,648,594,36,31);
    checkbox(0,Autorun,tr(S::Autorun),38,644,222);
    checkbox(0,Notice,tr(S::Notifications),270,644,220);
    wizardLabel(0,tr(S::SetupTheme),501,649,125,20,WizardBackdrop);
    combo(0,Theme,630,643,176,{tr(S::SystemTheme),tr(S::LightTheme),tr(S::DarkTheme)});

    groups.push_back({0,{703,81,1015,451}});
    title(S::SetupGuide,719,92,281);
    title(S::SetupGuideOpen,782,130,219);
    add(0,WizardShortcut,WC_STATICW,L"",SS_OWNERDRAW,782,151,222,43);
    title(S::SetupGuidePaste,782,205,219);
    caption(S::SetupPaste,782,227,219,47);
    title(S::Save,782,280,219);
    caption(S::SetupSave,782,302,219,47);
    title(S::SetupPreviewTitle,782,355,219);
    caption(S::SetupPreview,782,377,219,61);
    add(0,HistoryIndicator,WC_STATICW,tr(historyStateLabel(app.clipboardHistoryState())),SS_OWNERDRAW,719,467,291,22);
    add(0,SystemSettings,WC_BUTTONW,tr(S::HistoryEnable),WS_TABSTOP|BS_OWNERDRAW,719,493,91,25);
    caption(S::HistoryGuide,719,526,281,50,WizardBackdrop);
    control(window,WC_BUTTONW,tr(S::SetupStart),WS_TABSTOP|BS_OWNERDRAW,Confirm);
    control(window,WC_BUTTONW,tr(S::SetupSkip),WS_TABSTOP|BS_OWNERDRAW,WizardSkip);

    selectWizardChoice(PresetRegular,PresetCustom,
        !draft.automatic && draft.previews && draft.smoothScroll && draft.compactChoice==PasteItem?PresetRegular:
        draft.automatic && draft.images && !draft.text && draft.previews?PresetScreens:PresetCustom);
    const auto key=draft.keys[OpenKey];
    selectWizardChoice(ShortcutStandard,ShortcutCustom,draft.replaceWinV?ShortcutReplace:
        key==Key{MOD_CONTROL|MOD_SHIFT,'V'}?ShortcutStandard:
        key==Key{MOD_WIN|MOD_SHIFT,'V'}?ShortcutAlternate:ShortcutCustom);
    selectWizardChoice(SaveManual,SaveAutomatic,draft.automatic?SaveAutomatic:SaveManual);
    SendDlgItemMessageW(window,Theme,CB_SETCURSEL,draft.theme,0);
    for (const auto [id,value]:{std::pair{Autorun,draft.autorun},std::pair{Notice,draft.notice},
         std::pair{AutoImages,draft.images},std::pair{AutoText,draft.text}})
        CheckDlgButton(window,id,value?BST_CHECKED:BST_UNCHECKED);
    syncWizard();
}
void Options::updateWizardHistory() {
    SetDlgItemTextW(window,HistoryIndicator,tr(historyStateLabel(app.clipboardHistoryState())));
    InvalidateRect(GetDlgItem(window,HistoryIndicator),nullptr,FALSE);
    layout();
}
void Options::syncWizard() {
    const int selected=selectedWizardChoice(ShortcutStandard,ShortcutCustom);
    const auto text=selected==ShortcutStandard?L"Ctrl+Shift+V":selected==ShortcutReplace?L"Win+V":
        selected==ShortcutAlternate?L"Win+Shift+V":keyLabel(draft.keys[OpenKey]);
    SetDlgItemTextW(window,WizardShortcut,text.c_str());
    InvalidateRect(GetDlgItem(window,WizardShortcut),nullptr,FALSE);
    if (!recordField) SetDlgItemTextW(window,KeyOpen,keyLabel(draft.keys[OpenKey]).c_str());
    EnableWindow(GetDlgItem(window,KeyOpen),selected==ShortcutCustom);
    EnableWindow(GetDlgItem(window,WizardEditKey),selected==ShortcutCustom);
    const bool automatic=IsDlgButtonChecked(window,SaveAutomatic)==BST_CHECKED;
    for (int id:{AutoImages,AutoText}) {
        auto child=GetDlgItem(window,id);
        EnableWindow(child,automatic);
        InvalidateRect(child,nullptr,FALSE);
    }
}
void Options::setWizardPreset(int preset) {
    if (preset==PresetCustom) return;
    selectWizardChoice(SaveManual,SaveAutomatic,preset==PresetRegular?SaveManual:SaveAutomatic);
    CheckDlgButton(window,AutoImages,BST_CHECKED);
    CheckDlgButton(window,AutoText,BST_UNCHECKED);
    draft.previews=true;
    if (preset==PresetRegular) {
        draft.compactChoice=PasteItem;
        draft.smoothScroll=true;
    }
}
void Options::finishWizard(bool skip) {
    endRecord();
    if (skip) app.skipSetup();
    else {
        auto value=draft;
        const auto checked=[&](int id){return SendDlgItemMessageW(window,id,BM_GETCHECK,0,0)==BST_CHECKED;};
        const auto selected=[&](int id){return SendDlgItemMessageW(window,id,CB_GETCURSEL,0,0);};
        value.automatic=checked(SaveAutomatic);
        value.images=checked(AutoImages);
        value.text=checked(AutoText);
        if (value.automatic && !value.images && !value.text) throw Error(tr(S::AutoNoFormats));
        const auto shortcut=selectedWizardChoice(ShortcutStandard,ShortcutCustom);
        value.replaceWinV=shortcut==ShortcutReplace;
        if (shortcut==ShortcutStandard || shortcut==ShortcutReplace) value.keys[OpenKey]=Settings::defaults().keys[OpenKey];
        else if (shortcut==ShortcutAlternate) value.keys[OpenKey]={MOD_WIN|MOD_SHIFT,'V'};
        value.folder=controlText(GetDlgItem(window,Folder));
        value.autorun=checked(Autorun);
        value.notice=checked(Notice);
        value.theme=static_cast<int>(selected(Theme));
        value.setupComplete=true;
        std::wstring error;
        if (!app.applied(value,error)) throw Error(std::move(error));
    }
    const auto target=owner;
    DestroyWindow(window);
    PostMessageW(target,openExisting,0,0);
}

void Options::layout() {
#ifdef CS_UI_FIXTURE
    Timing::Sample sample(layoutTiming);
#endif
    RECT rect{};
    GetClientRect(window,&rect);
    const int rawWidth=MulDiv(rect.right,96,dpi),height=MulDiv(rect.bottom,96,dpi);
    if (rawWidth<40 || height<80) return;
    const int width=rawWidth-15;
    if (fontDpi!=dpi || (!wizard && !tabWidths[0])) {
        if (fontDpi!=dpi) {
            if (font) DeleteObject(font);
            if (heading) DeleteObject(heading);
            font=uiFont(dpi);
            heading=uiFont(dpi,true,wizard?12:11);
            if (wizard) {
                if (wizardTitle) DeleteObject(wizardTitle);
                if (wizardButtonFont) DeleteObject(wizardButtonFont);
                wizardTitle=uiFont(dpi,true,22);
                wizardButtonFont=uiFont(dpi,true);
            }
            fontDpi=dpi;
        }
        for (HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
        for (const auto& field:fields) {
            if (field.title) SendMessageW(field.window,WM_SETFONT,reinterpret_cast<WPARAM>(heading),FALSE);
            if (field.combo) {
                SendMessageW(field.window,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),MulDiv(23,dpi,96));
                SendMessageW(field.window,CB_SETITEMHEIGHT,0,MulDiv(26,dpi,96));
            }
        }
        if (!wizard) for (int id=SectionGeneral;id<=SectionMaintenance;++id)
            tabWidths[id-SectionGeneral]=MulDiv(measureText(font,controlText(GetDlgItem(window,id))),96,dpi)+15;
        updateTips();
    }
    hideSuggestions();
    ChildLayout batch(window,ChildRedraw::AfterBatch);
    auto place=[&](int id,int x,int y,int w,int h){batch.place(GetDlgItem(window,id),x,y,w,h,dpi);};
    int x=16,y=12;
    if (!wizard) for (int id=SectionGeneral;id<=SectionMaintenance;++id) {
        int w=tabWidths[id-SectionGeneral];
        if (x+w>width-15 && x>16) { x=16; y+=37; }
        place(id,x,y,w,31);
        x+=w+6;
    }
    header=wizard?wizardHeader:y+46;
    const int footer=wizard?58:52;
    pageWidth=width;
    pageBottom=height-footer-2;
    updateScrollRange();
    scroll=std::clamp(scroll,0,maxScroll);
    pageExtent=std::max(1,height-header-footer-1);
    placePage(batch);
    if (wizard) {
        place(Confirm,width-190,height-48,184,38);
        place(WizardSkip,width-317,height-48,115,38);
    } else {
        place(Confirm,width-356,height-43,108,31);
        place(Apply,width-239,height-43,104,31);
        place(Cancel,width-126,height-43,110,31);
    }
    batch.apply();
    updateScrollbar(track,maxScroll+pageExtent,pageExtent,scroll);
    InvalidateRect(window,nullptr,FALSE);
}

void Options::placePage(ChildLayout& batch) {
    batch.place(track,pageWidth,header,15,pageExtent,dpi,maxScroll>0);
    const int offset=wizard?0:header-58;
    const auto scale=[&](int px){return MulDiv(px,pageWidth,wizard?wizardWidth-15:752);};
    for (auto& field:fields) {
        const int y=field.y+offset-scroll;
        const int id=GetDlgCtrlID(field.window);
        const bool shown=field.page==selectedPage && y>=header &&
            y+(field.combo?29:field.h)<=pageBottom &&
            (id!=MaintainNote || GetWindowTextLengthW(field.window)>0) &&
            (id!=SystemSettings || app.clipboardHistoryState()==HistoryState::Disabled);
        if (!shown) {
            if (field.placedDpi) batch.place(field.window,0,0,0,0,dpi,false);
            field.placedDpi=0;
            continue;
        }
        const int x=scale(field.x);
        const RECT bounds{x,y,scale(field.x+field.w)-x,field.h};
        if (field.placedDpi!=dpi || !EqualRect(&bounds,&field.placed)) {
            batch.place(field.window,bounds.left,bounds.top,bounds.right,bounds.bottom,dpi);
            field.placed=bounds;
            field.placedDpi=dpi;
        }
    }
}
void Options::updateScrollRange() {
    int bottom=selectedPage==9?414:0;
    for (const auto& group:groups)
        if (group.page==selectedPage) bottom=std::max(bottom,static_cast<int>(group.bounds.bottom));
    maxScroll=std::max(0,wizard?wizardBottom-pageBottom:bottom+header-49-pageBottom);
}
void Options::updatePage(int position,bool pageChanged) {
    if (pageChanged) updateScrollRange();
    position=std::clamp(position,0,maxScroll);
    if (position==scroll && !pageChanged) return;
    hideSuggestions();
    scroll=position;
    // Changing pages only hides or shows controls; scrolling translates visible controls.
    ChildLayout batch(window,pageChanged?ChildRedraw::Native:ChildRedraw::AfterBatch);
    placePage(batch);
    batch.apply();
    updateScrollbar(track,maxScroll+pageExtent,pageExtent,scroll);
    RECT client{};
    GetClientRect(window,&client);
    const RECT content{0,MulDiv(header,dpi,96),client.right,MulDiv(pageBottom+2,dpi,96)};
    InvalidateRect(window,&content,FALSE);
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
    if (selectedPage == 9) maintenanceInfo();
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
        SYSTEMTIME now{};
        GetLocalTime(&now);
        SetDlgItemTextW(window,Tree,treePreview(preview,&now).c_str());
        auto names=std::wstring(tr(S::Image))+L"  "+exportPath(preview,now,Kind::Image,1).filename().native()+
            L"\r\n"+tr(S::Text)+L"  "+exportPath(preview,now,Kind::Text,1).filename().native();
        SetDlgItemTextW(window,NameSample,names.c_str());
    } catch (...) {
        SetDlgItemTextW(window,Tree,tr(S::FinishName));
        SetDlgItemTextW(window,NameSample,tr(S::FinishName));
    }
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
    if (!logs && !wizard) updateTree();
}
void Options::apply(bool close) {
    endRecord();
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
    const auto text=app.updateText();
    if (controlText(GetDlgItem(window,UpdateInfo))!=text) SetDlgItemTextW(window,UpdateInfo,text.c_str());
    EnableWindow(GetDlgItem(window,UpdateCheck),app.updateConfigured()&&!app.updateRunning());
    EnableWindow(GetDlgItem(window,UpdateDownload),app.downloadAvailable());
    EnableWindow(GetDlgItem(window,UpdatePage),app.releaseAvailable()&&!app.updateRunning());
    EnableWindow(GetDlgItem(window,UpdateCancel),app.updateCancellable());
    SetDlgItemTextW(window,UpdateInstall,tr(app.packagePortable()?S::UpdateOpenZip:S::UpdateInstall));
    EnableWindow(GetDlgItem(window,UpdateInstall),app.packageAvailable());
    EnableWindow(GetDlgItem(window,UpdateFolder),app.packageAvailable());
    if (app.updateDownloading() && selectedPage==8) SetTimer(window,67,180,nullptr);
    else KillTimer(window,67);
}
void Options::maintenanceInfo() {
    const auto size=std::wstring(tr(S::MaintenanceCacheSize))+L"  "+std::to_wstring(app.cacheBytes())+L" "+tr(S::MaintenanceBytes);
    SetDlgItemTextW(window,MaintainSize,size.c_str());
    const bool available=!installedUninstaller().empty();
    std::error_code ec;
    const auto unavailable=fs::is_regular_file(fs::path(modulePath()).parent_path()/L"installed.flag",ec)?
        S::MaintenanceNoUninstaller:S::MaintenancePortable;
    EnableWindow(GetDlgItem(window,MaintainKeep),available);
    EnableWindow(GetDlgItem(window,MaintainPurge),available);
    SetDlgItemTextW(window,MaintainKeepHelp,tr(available?S::MaintenanceKeepHelp:unavailable));
    SetDlgItemTextW(window,MaintainPurgeHelp,tr(available?S::MaintenancePurgeHelp:unavailable));
}
void Options::maintenanceCommand(int id) {
    if (id==MaintainKeep || id==MaintainPurge) {
        const auto uninstaller=installedUninstaller();
        if (uninstaller.empty()) return;
        const auto args=id==MaintainKeep?L"/MODE=keep-settings /NORESTART":L"/MODE=purge /NORESTART";
#ifdef CS_UI_FIXTURE
        if (fixtureMaintenanceConsent) {
            writeUnicode(uninstaller.parent_path()/L"QaConfig"/L"uninstall-launch.txt",uninstaller.native()+L"\n"+args);
            return;
        }
#endif
        const auto result=ShellExecuteW(window,L"open",uninstaller.c_str(),args,uninstaller.parent_path().c_str(),SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result)<=32) throw Error(tr(S::MaintenanceLaunchFailed));
        return;
    }
    const bool cache=id==MaintainClear;
    bool confirmed=false;
#ifdef CS_UI_FIXTURE
    if (fixtureMaintenanceConsent) confirmed=*fixtureMaintenanceConsent;
    else
#endif
        confirmed=MessageBoxW(window,tr(cache?S::MaintenanceClearConfirm:S::MaintenanceResetConfirm),tr(S::Maintenance),
                              MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES;
    if (!confirmed) return;
    if (cache) {
        const auto freed=app.clearCache();
        const auto note=std::wstring(tr(S::MaintenanceCacheFreed))+L"  "+std::to_wstring(freed)+L" "+tr(S::MaintenanceBytes);
        SetDlgItemTextW(window,MaintainNote,note.c_str());
        maintenanceInfo();
    } else {
        std::wstring error;
        if (!app.resetSettings(error)) throw Error(std::move(error));
        draft=app.settings;
        fill();
        paletteChanged();
        SetDlgItemTextW(window,MaintainNote,tr(S::MaintenanceResetDone));
    }
    layout();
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
namespace {
constexpr std::wstring_view tokens[]{L"date",L"time",L"ms",L"type",L"n",L"default"};
constexpr S tokenLabels[]{S::TokenDate,S::TokenTime,S::TokenMillis,S::TokenType,S::TokenNumber,S::TokenDefault};
std::wstring tokenText(unsigned token) { return L"{"+std::wstring(tokens[token])+L"}"; }
std::wstring nameHint(unsigned token) { return tokenText(token)+L" — "+tr(tokenLabels[token]); }
bool nameBoundary(wchar_t ch) { return ch==L'_' || ch==L'-' || ch==L' ' || ch==L'.'; }
}
void Options::hideSuggestions() {
    if (suggestions && (GetWindowLongPtrW(suggestions,GWL_STYLE)&WS_VISIBLE)) ShowWindow(suggestions,SW_HIDE);
}
void Options::showSuggestions(bool verifyFocus) {
    if (loading || selectedPage!=3 || !suggestions) return;
    const auto edit=GetDlgItem(window,Pattern);
    if (verifyFocus && GetFocus()!=edit) return;
    DWORD left{},right{};
    SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&left),reinterpret_cast<LPARAM>(&right));
    const auto current=controlText(edit);
    if (left!=right || right>current.size()) { hideSuggestions(); return; }
    auto start=left;
    while (start && !nameBoundary(current[start-1]) && current[start-1]!=L'{' && current[start-1]!=L'}') --start;
    bool braced=start && current[start-1]==L'{';
    auto prefix=current.substr(start,right-start);
    for (auto& ch:prefix) ch=static_cast<wchar_t>(towlower(ch));
    if (prefix.empty() && !braced) { hideSuggestions(); return; }
    offered.clear();
    for (unsigned i=0;i<std::size(tokens);++i) {
        const bool shortMillis=i==2 && prefix==L"ms";
        if (tokens[i].starts_with(prefix) || shortMillis) offered.push_back(i);
    }
    if (offered.empty()) { hideSuggestions(); return; }
    fragmentStart=braced?start-1:start;
    fragmentEnd=right;
    while (fragmentEnd<current.size() && !nameBoundary(current[fragmentEnd]) &&
           current[fragmentEnd]!=L'{' && current[fragmentEnd]!=L'}') ++fragmentEnd;
    if (braced && fragmentEnd<current.size() && current[fragmentEnd]==L'}') ++fragmentEnd;
    SendMessageW(suggestions,LB_RESETCONTENT,0,0);
    SendMessageW(suggestions,LB_SETITEMHEIGHT,0,MulDiv(26,dpi,96));
    for (auto token:offered) {
        auto label=nameHint(token);
        SendMessageW(suggestions,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(suggestions,LB_SETCURSEL,0,0);
    RECT rect{},client{};
    GetWindowRect(edit,&rect);
    MapWindowPoints(nullptr,window,reinterpret_cast<POINT*>(&rect),2);
    GetClientRect(window,&client);
    const int h=MulDiv(26*static_cast<int>(offered.size())+4,dpi,96);
    const auto y=rect.bottom+h<=client.bottom-MulDiv(52,dpi,96)?rect.bottom:
        std::max<LONG>(MulDiv(header,dpi,96),rect.top-h);
    SetWindowPos(suggestions,HWND_TOP,rect.left,y,rect.right-rect.left,h,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOCOPYBITS);
}
void Options::insertName(unsigned token,bool completion) {
    const auto edit=GetDlgItem(window,Pattern);
    const auto current=controlText(edit);
    DWORD begin{},end{};
    SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
    std::wstring insert=tokenText(token);
    if (completion) { begin=fragmentStart; end=fragmentEnd; }
    else if (token==5) { begin=0; end=static_cast<DWORD>(current.size()); }
    else {
        begin=end;
        if (GetKeyState(VK_SHIFT)>=0) {
            if (begin && begin<=current.size() && !nameBoundary(current[begin-1])) insert.insert(0,1,L'_');
            if (end<current.size() && !nameBoundary(current[end])) insert+=L'_';
        }
    }
    if (end>current.size() || begin>end || current.size()-end+begin+insert.size()>160) return;
    hideSuggestions();
    SendMessageW(edit,EM_SETSEL,begin,end);
    SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(insert.c_str()));
#ifndef CS_UI_FIXTURE
    SetFocus(edit);
#endif
    hideSuggestions();
}
LRESULT CALLBACK Options::patternProc(HWND field,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    auto self=reinterpret_cast<Options*>(data);
    const auto result=DefSubclassProc(field,msg,w,l);
    if (msg==WM_KEYUP && (w==VK_LEFT || w==VK_RIGHT || w==VK_HOME || w==VK_END)) self->showSuggestions();
    if (msg==WM_LBUTTONUP || msg==WM_CHAR || msg==WM_PASTE || msg==WM_CUT || msg==WM_UNDO)
        self->showSuggestions();
    if (msg==WM_KILLFOCUS && reinterpret_cast<HWND>(w)!=self->suggestions) self->hideSuggestions();
    return result;
}
LRESULT CALLBACK Options::suggestionProc(HWND list,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto self=reinterpret_cast<Options*>(data);
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(list,suggestionProc,id);
    if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg==WM_LBUTTONUP) {
        auto item=SendMessageW(list,LB_ITEMFROMPOINT,0,l);
        if (!HIWORD(item) && LOWORD(item)<self->offered.size()) {
            if (GetCapture()==list) ReleaseCapture();
            self->insertName(self->offered[LOWORD(item)],true);
            return 0;
        }
    }
    return DefSubclassProc(list,msg,w,l);
}
void Options::beginRecord(HWND field) {
    if (recordField==field) return;
    if (recordField) endRecord();
    recordField=field;
    app.recordShortcut(true);
    SetWindowTextW(field,tr(S::RecordingKeys));
    SetDlgItemTextW(window,KeyStatus,tr(S::RecordKeys));
    InvalidateRect(field,nullptr,TRUE);
}
void Options::endRecord() {
    auto field=std::exchange(recordField,nullptr);
    if (!field) return;
    app.recordShortcut(false);
    auto idx=GetDlgCtrlID(field)-KeyOpen;
    if (idx>=0 && idx<KeyCount) SetWindowTextW(field,keyLabel(draft.keys[idx]).c_str());
    SetDlgItemTextW(window,KeyStatus,L"");
    InvalidateRect(field,nullptr,TRUE);
    if (wizard) syncWizard();
}
bool Options::input(const MSG& msg) {
    if (msg.message!=WM_KEYDOWN && msg.message!=WM_SYSKEYDOWN) return false;
    if (msg.hwnd==GetDlgItem(window,Pattern) && IsWindowVisible(suggestions)) {
        const auto current=static_cast<int>(SendMessageW(suggestions,LB_GETCURSEL,0,0));
        switch (msg.wParam) {
        case VK_ESCAPE: hideSuggestions(); return true;
        case VK_TAB: case VK_RETURN:
            if (current>=0 && static_cast<size_t>(current)<offered.size()) insertName(offered[current],true);
            return true;
        case VK_UP: case VK_DOWN: {
            const auto next=std::clamp(current+(msg.wParam==VK_UP?-1:1),0,static_cast<int>(offered.size())-1);
            SendMessageW(suggestions,LB_SETCURSEL,next,0);
            return true;
        }
        }
    }
    const auto id=GetDlgCtrlID(msg.hwnd);
    if (msg.hwnd && IsChild(window,msg.hwnd) && id>=KeyOpen && id<KeyOpen+static_cast<int>(KeyCount)) {
        if (recordField==msg.hwnd || msg.wParam==VK_RETURN || msg.wParam==VK_SPACE) {
            SendMessageW(msg.hwnd,msg.message,msg.wParam,msg.lParam);
            return true;
        }
    }
    return false;
}
bool Options::handleInput(HWND hwnd,const MSG& msg) {
    auto self=reinterpret_cast<Options*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    return self && (msg.hwnd==hwnd || IsChild(hwnd,msg.hwnd)) && self->input(msg);
}
LRESULT CALLBACK Options::capture(HWND field,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    auto& self=*reinterpret_cast<Options*>(data);
    if (msg==WM_LBUTTONDOWN) {
#ifndef CS_UI_FIXTURE
        SetFocus(field);
#endif
        self.beginRecord(field);
        return 0;
    }
    if (msg==WM_KILLFOCUS && self.recordField==field) self.endRecord();
    if (msg==WM_GETDLGCODE && self.recordField==field) return DLGC_WANTALLKEYS;
    if (msg==WM_KEYDOWN || msg==WM_SYSKEYDOWN) {
        const auto vk=static_cast<UINT>(w);
        if (self.recordField!=field) {
            if (vk==VK_RETURN || vk==VK_SPACE) { self.beginRecord(field); return 0; }
            return DefSubclassProc(field,msg,w,l);
        }
        if (vk==VK_ESCAPE) { self.endRecord(); return 0; }
        if (vk==VK_CONTROL || vk==VK_SHIFT || vk==VK_MENU || vk==VK_LWIN || vk==VK_RWIN) return 0;
        if (l&(1LL<<30)) return 0;
        UINT mods=0;
        if (GetKeyState(VK_CONTROL)<0) mods|=MOD_CONTROL;
        if (GetKeyState(VK_MENU)<0) mods|=MOD_ALT;
        if (GetKeyState(VK_SHIFT)<0) mods|=MOD_SHIFT;
        if (GetKeyState(VK_LWIN)<0 || GetKeyState(VK_RWIN)<0) mods|=MOD_WIN;
        if (!validShortcut({mods,vk})) {
            SetDlgItemTextW(self.window,KeyStatus,tr(S::KeyReserved));
            return 0;
        }
        self.draft.keys[GetDlgCtrlID(field)-KeyOpen]={mods,vk};
        self.endRecord();
        return 0;
    }
    return DefSubclassProc(field,msg,w,l);
}
void Options::paletteChanged() {
    colors=Palette::resolve(wizard?draft.theme:app.settings.theme);
    if (wizard && colors.back==RGB(26,29,36)) {
        colors.back=RGB(18,24,32);
        colors.paper=RGB(25,32,41);
        colors.border=RGB(59,71,86);
        colors.selected=RGB(24,50,76);
        colors.hover=RGB(34,44,57);
    }
    if (paper) DeleteObject(paper);
    if (backdrop) DeleteObject(backdrop);
    if (recordBrush) DeleteObject(recordBrush);
    paper = CreateSolidBrush(colors.paper);
    backdrop = CreateSolidBrush(colors.back);
    BOOL dark=GetRValue(colors.paper)<128;
    recordColor=dark?RGB(35,72,55):RGB(219,242,224);
    recordBrush=CreateSolidBrush(recordColor);
    styleScrollbar(track,colors);
    DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof dark);
    SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
    updateTips();
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN|RDW_FRAME);
}
void Options::paintButton(const DRAWITEMSTRUCT& item) {
    const int id = static_cast<int>(item.CtlID);
    const bool active = id == SectionGeneral + selectedPage;
    const bool primary = id == Confirm;
    const bool enabled=(item.itemState&ODS_DISABLED)==0;
    const bool pressed=enabled && (item.itemState&ODS_SELECTED);
    const bool over=enabled && hovered(item.hwndItem);
    const bool deleting=id==MaintainKeep || id==MaintainPurge;
    const bool danger=deleting && !(item.itemState&ODS_DISABLED) && !(colors.back==colors.paper && colors.ink==colors.border);
    const bool helpButton = id >= HelpAutoRun && id <= HelpLog;
    const bool inGroup = helpButton || id == Browse || id == AppFolder || id == Reset ||
        (id >= LogBrowse && id <= DiagCopy) || (id>=UpdateCheck && id<=UpdateCancel) ||
        id==WizardAgain || id==UpdateInstall || id==UpdateFolder || (id>=MaintainClear && id<=MaintainPurge);
    RECT r = item.rcItem;
    HDC dc = item.hDC;
    FillRect(dc, &r, inGroup ? paper : backdrop);
    auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    HGDIOBJ oldFont = SelectObject(dc, wizard && primary?wizardButtonFont:font);
    if (helpButton) {
        int i = MulDiv(20,dpi,96);
        InflateRect(&r,-(r.right-r.left-i)/2,-(r.bottom-r.top-i)/2);
    }
    const auto face=pressed?colors.pressed:active?colors.selected:primary?colors.accent:
        over?colors.hover:colors.paper;
    SetDCBrushColor(dc,face);
    SetDCPenColor(dc,active || primary?colors.accent:colors.border);
    const int radius = MulDiv(helpButton ? 21 : 9, dpi, 96);
    if (danger) {
        const bool dark=GetRValue(colors.paper)<128;
        SetDCBrushColor(dc,dark?(over?RGB(92,46,52):RGB(68,38,43)):(over?RGB(251,220,223):RGB(253,235,237)));
        SetDCPenColor(dc,dark?RGB(133,74,79):RGB(220,166,170));
    }
    RoundRect(dc,r.left,r.top,r.right,r.bottom,radius,radius);
    COLORREF foreground = primary ? (GetRValue(face) < 80 ? RGB(255,255,255) : RGB(17,33,55)) :
                         active ? colors.accentText : colors.ink;
    std::optional<Glyph> glyph;
    if (danger) foreground=GetRValue(colors.paper)<128?RGB(253,199,201):RGB(143,47,55);
    if (helpButton) glyph=Glyph::Help;
    else if (id==Browse || id==LogBrowse || id==LogOpenFolder || id==AppFolder) glyph=Glyph::Folder;
    else if (id==Confirm) glyph=wizard?Glyph::Check:Glyph::Save;
    else if (id==UpdateCheck || id==UpdateDownload) glyph=Glyph::Download;
    else if (deleting) glyph=Glyph::Exit;
    else if (id==MaintainClear || id==MaintainReset) glyph=Glyph::Refresh;
    const bool iconOnly=wizard && (id==Browse || id==WizardEditKey);
    if (id==WizardEditKey) putText(dc,L"✎",r,DT_CENTER|DT_SINGLELINE|DT_VCENTER,
        item.itemState&ODS_DISABLED?colors.muted:foreground);
    if (glyph) {
        int size=MulDiv(15,dpi,96);
        int x=helpButton || iconOnly?(r.left+r.right-size)/2:r.left+MulDiv(wizard && primary?13:8,dpi,96);
        drawIcon(dc,*glyph,x,(r.top+r.bottom-size)/2,size,foreground);
        if (!helpButton && !iconOnly) r.left+=MulDiv(wizard && primary?27:22,dpi,96);
    }
    if (!helpButton && !iconOnly) putText(dc,controlText(item.hwndItem),r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,
        item.itemState & ODS_DISABLED ? colors.muted : foreground);
    if (item.itemState&ODS_FOCUS) paintFocus(item.hwndItem,dc,item.rcItem,colors,dpi);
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
    if (item.itemState&ODS_COMBOBOXEDIT) return;
    const bool selected=(item.itemState&ODS_SELECTED)!=0;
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
    if ((item.itemState & ODS_FOCUS) && selected) paintFocus(item.hwndItem,dc,item.rcItem,colors,dpi);
}
LRESULT CALLBACK Options::paintCombo(HWND child,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto& self=*reinterpret_cast<Options*>(data);
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(child,paintCombo,id);
    if (msg==WM_MOUSEWHEEL && !SendMessageW(child,CB_GETDROPPEDSTATE,0,0))
        return SendMessageW(self.window,msg,w,l);
    if (msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORSTATIC) {
        const auto dc=reinterpret_cast<HDC>(w);
        SetTextColor(dc,self.colors.ink);
        SetBkColor(dc,self.colors.paper);
        return reinterpret_cast<LRESULT>(self.paper);
    }
    if (msg==WM_ERASEBKGND) return 1;
    if (msg!=WM_PAINT && msg!=WM_PRINTCLIENT) {
        const auto result=DefSubclassProc(child,msg,w,l);
        if (msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_UPDATEUISTATE || msg==CB_SETCURSEL)
            InvalidateRect(child,nullptr,FALSE);
        return result;
    }
    PAINTSTRUCT ps{};
    auto dc=msg==WM_PAINT?BeginPaint(child,&ps):reinterpret_cast<HDC>(w);
    auto paint=dc;
    auto buffer=msg==WM_PAINT && !IsRectEmpty(&ps.rcPaint)
        ?BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&paint):nullptr;
    RECT bounds{};
    GetClientRect(child,&bounds);
    const auto dp=[&](int n){return MulDiv(n,self.dpi,96);};
    const auto& colors=self.colors;
    const bool editable=(GetWindowLongPtrW(child,GWL_STYLE)&3)==CBS_DROPDOWN;
    COMBOBOXINFO info{sizeof info};
    GetComboBoxInfo(child,&info);
    const auto border=GetFocus()==child || GetFocus()==info.hwndItem?colors.accent:colors.border;
    if (editable) {
        // The native edit is a child window. Limit the custom frame to the collapsed control.
        cs::fill(paint,bounds,colors.paper);
        auto pen=SelectObject(paint,GetStockObject(DC_PEN));
        auto brush=SelectObject(paint,GetStockObject(NULL_BRUSH));
        SetDCPenColor(paint,border);
        Rectangle(paint,bounds.left,bounds.top,bounds.right,bounds.bottom);
        SelectObject(paint,brush);
        SelectObject(paint,pen);
    } else {
        cs::fill(paint,bounds,self.wizard?colors.back:colors.paper);
        rounded(paint,bounds,dp(self.wizard?10:6),colors.paper,border);
        if (self.wizard) drawIcon(paint,Glyph::Open,dp(8),(bounds.bottom-dp(15))/2,dp(15),colors.muted);
        const auto font=SelectObject(paint,self.font);
        putText(paint,controlText(child),{dp(self.wizard?31:6),0,bounds.right-dp(24),bounds.bottom},
            DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,IsWindowEnabled(child)?colors.ink:colors.muted);
        SelectObject(paint,font);
    }
    drawIcon(paint,Glyph::Down,bounds.right-dp(21),(bounds.bottom-dp(14))/2,dp(14),colors.muted);
    if (buffer) EndBufferedPaint(buffer,TRUE);
    if (msg==WM_PAINT) EndPaint(child,&ps);
    return 0;
}
LRESULT CALLBACK Options::paintCheckbox(HWND child, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto& self=*reinterpret_cast<Options*>(data);
    if (msg==WM_ERASEBKGND) return 1;
    if (msg==WM_ENABLE) {
        InvalidateRect(child,nullptr,FALSE);
        return 0;
    }
    if (msg!=WM_PAINT && msg!=WM_PRINTCLIENT && msg!=WM_PRINT) {
        const auto result=DefSubclassProc(child,msg,w,l);
        if (msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_UPDATEUISTATE ||
                msg==BM_SETSTATE || msg==BM_SETCHECK)
            InvalidateRect(child,nullptr,FALSE);
        return result;
    }
    PAINTSTRUCT paint{};
    auto target=msg==WM_PAINT?BeginPaint(child,&paint):reinterpret_cast<HDC>(w);
    auto dc=target;
    auto buffer=msg==WM_PAINT && !IsRectEmpty(&paint.rcPaint)
        ?BeginBufferedPaint(target,&paint.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&dc):nullptr;
    RECT bounds{};
    GetClientRect(child, &bounds);
    const auto scale = [&self](int value) { return MulDiv(value, self.dpi, 96); };
    const int id=GetDlgCtrlID(child);
    const bool preset=id>=PresetRegular && id<=PresetCustom;
    const bool radio=preset || (id>=ShortcutStandard && id<=SaveAutomatic);
    const auto background=self.wizard && (preset || id==Autorun || id==Notice)?self.colors.back:self.colors.paper;
    cs::fill(dc,bounds,background);
    const bool enabled=IsWindowEnabled(child)!=FALSE;
    bool checked=enabled && SendMessageW(child,BM_GETCHECK,0,0)==BST_CHECKED;
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    auto oldFont = SelectObject(dc, self.font);
    int x=0,y=(bounds.bottom-scale(17))/2;
    auto indicatorBackground=background;
    if (preset) {
        const bool pressed=enabled && (SendMessageW(child,BM_GETSTATE,0,0)&BST_PUSHED);
        indicatorBackground=pressed?self.colors.pressed:checked?self.colors.selected:
            enabled && hovered(child)?self.colors.hover:self.colors.paper;
        rounded(dc,bounds,scale(12),indicatorBackground,checked?self.colors.accent:self.colors.border);
        x=bounds.right-scale(23);
        y=scale(10);
    }
    SetDCBrushColor(dc,checked && !radio?self.colors.accent:indicatorBackground);
    SetDCPenColor(dc, checked ? self.colors.accent : self.colors.muted);
    if (radio) {
        Ellipse(dc,x,y,x+scale(17),y+scale(17));
        if (checked) {
            SetDCBrushColor(dc,self.colors.accent);
            Ellipse(dc,x+scale(4),y+scale(4),x+scale(13),y+scale(13));
        }
    } else RoundRect(dc,x,y,x+scale(17),y+scale(17),scale(5),scale(5));
    if (checked && !radio) {
        SetDCPenColor(dc, GetRValue(self.colors.accent) < 50 ? RGB(255,255,255) : RGB(17,33,55));
        MoveToEx(dc, scale(4), y + scale(9), nullptr);
        LineTo(dc, scale(7), y + scale(12));
        LineTo(dc, scale(13), y + scale(5));
    }
    auto label = controlText(child);
    if (preset) {
        const auto index=id-PresetRegular;
        drawIcon(dc,presetIcons[index],scale(12),scale(11),scale(25),checked?self.colors.accent:self.colors.ink);
        SelectObject(dc,self.wizardButtonFont);
        putText(dc,label,{scale(45),scale(7),x-scale(4),scale(30)},DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,self.colors.ink);
        SelectObject(dc,self.font);
        putText(dc,tr(presetDescriptions[index]),{scale(45),scale(31),bounds.right-scale(8),bounds.bottom-scale(2)},
                DT_WORDBREAK,self.colors.muted);
    } else {
        bounds.left=scale(25);
        if (self.wizard) {
            putText(dc,label,bounds,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,enabled?self.colors.ink:self.colors.muted);
        } else {
            RECT textArea=bounds;
            DrawTextW(dc,label.c_str(),static_cast<int>(label.size()),&textArea,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
            bounds.top+=std::max<LONG>(0,bounds.bottom-(textArea.bottom-textArea.top))/2;
            putText(dc,label,bounds,DT_WORDBREAK|DT_EDITCONTROL|DT_END_ELLIPSIS,enabled?self.colors.ink:self.colors.muted);
        }
    }
    if (GetFocus()==child) {
        GetClientRect(child,&bounds);
        paintFocus(child,dc,bounds,self.colors,self.dpi);
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    if (buffer) EndBufferedPaint(buffer,TRUE);
    if (msg==WM_PAINT) EndPaint(child,&paint);
    return 0;
}
COLORREF Options::wizardAlertColor() const {
    if (colors.back==colors.paper && colors.ink==colors.border) return colors.ink;
    return GetRValue(colors.paper)<128?RGB(250,181,66):RGB(138,83,10);
}
COLORREF Options::wizardAlertBackground() const {
    if (colors.back==colors.paper && colors.ink==colors.border) return colors.paper;
    return GetRValue(colors.paper)<128?RGB(47,38,24):RGB(255,247,229);
}
LRESULT CALLBACK Options::paintWizardLabel(HWND child,UINT msg,WPARAM w,LPARAM l,UINT_PTR surface,DWORD_PTR data) {
    if (msg==WM_ERASEBKGND) return 1;
    if (msg!=WM_PAINT && msg!=WM_PRINTCLIENT) return DefSubclassProc(child,msg,w,l);
    auto& self=*reinterpret_cast<Options*>(data);
    PAINTSTRUCT paint{};
    auto dc=msg==WM_PAINT?BeginPaint(child,&paint):reinterpret_cast<HDC>(w);
    RECT bounds{};
    GetClientRect(child,&bounds);
    const int id=GetDlgCtrlID(child);
    const auto old=SelectObject(dc,id==-2?self.heading:self.font);
    const auto background=surface==WizardAlert?self.wizardAlertBackground():
        surface==WizardBackdrop?self.colors.back:self.colors.paper;
    cs::fill(dc,bounds,background);
    putText(dc,controlText(child),bounds,DT_WORDBREAK,id==-3?self.colors.muted:self.colors.ink);
    SelectObject(dc,old);
    if (msg==WM_PAINT) EndPaint(child,&paint);
    return 0;
}
void Options::paintWizardHotkey(const DRAWITEMSTRUCT& item) {
    auto dc=item.hDC;
    const auto r=item.rcItem;
    cs::fill(dc,r,colors.paper);
    const auto dp=[&](int n){return MulDiv(n,dpi,96);};
    const auto value=controlText(item.hwndItem);
    const auto previous=SelectObject(dc,font);
    constexpr auto flags=DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS;
    const std::wstring_view press=tr(S::SetupGuidePress);
    const int pressWidth=measureText(font,press)+dp(5);
    const int count=static_cast<int>(std::ranges::count(value,L'+'))+1;
    if (pressWidth+measureText(heading,value)+count*dp(18)>r.right) {
        putText(dc,value,{0,0,r.right,dp(29)},flags,colors.ink);
    } else {
        putText(dc,press,{0,0,pressWidth,dp(29)},flags,colors.muted);
        SelectObject(dc,heading);
        int x=pressWidth;
        auto rest=std::wstring_view(value);
        while (!rest.empty()) {
            const auto split=rest.find(L'+');
            const auto key=rest.substr(0,split);
            const auto width=measureText(heading,key)+dp(11);
            const RECT pill{x,dp(2),x+width,dp(27)};
            rounded(dc,pill,dp(7),colors.hover,colors.border);
            putText(dc,key,pill,DT_SINGLELINE|DT_VCENTER|DT_CENTER,colors.ink);
            if (split==rest.npos) break;
            putText(dc,L"+",{pill.right,0,pill.right+dp(14),dp(29)},DT_SINGLELINE|DT_VCENTER|DT_CENTER,colors.muted);
            x=pill.right+dp(14);
            rest.remove_prefix(split+1);
        }
    }
    SelectObject(dc,previous);
}
void Options::paintPage(HDC dc) {
#ifdef CS_UI_FIXTURE
    Timing::Sample sample(paintTiming);
#endif
        RECT rect{};
        GetClientRect(window, &rect);
        FillRect(dc, &rect, backdrop);
        const auto dp=[&](int n){return MulDiv(n,dpi,96);};
        const LONG footer = rect.bottom-dp(wizard?58:52);
        cs::fill(dc,{0,footer,rect.right,footer+1},colors.border);
        const auto scaledX = [&](LONG pos) { return dp(MulDiv(pos,pageWidth,wizard?wizardWidth-15:752)); };
        const auto scaledY = [&](LONG pos) { return dp(pos+(wizard?0:header-58)-scroll); };
        if (wizard) {
            const auto previous=SelectObject(dc,wizardTitle);
            putText(dc,tr(S::SetupHeading),{scaledX(38),dp(7),scaledX(805),dp(40)},DT_SINGLELINE|DT_END_ELLIPSIS,colors.ink);
            SelectObject(dc,font);
            putText(dc,tr(S::SetupIntro),{scaledX(39),dp(43),scaledX(799),dp(64)},DT_SINGLELINE|DT_END_ELLIPSIS,colors.muted);
            putText(dc,tr(S::SetupStep),{scaledX(860),dp(18),scaledX(1012),dp(39)},DT_SINGLELINE|DT_RIGHT,colors.muted);
            rounded(dc,{scaledX(911),dp(48),scaledX(1012),dp(54)},dp(6),colors.accent,colors.accent);
            cs::fill(dc,{0,dp(header-1),rect.right,dp(header)},colors.border);
            SelectObject(dc,previous);
        }
        int clip = SaveDC(dc);
        if (clip) {
            IntersectClipRect(dc,0,MulDiv(header,dpi,96),rect.right,footer);
            for (const auto& g : groups) if (g.page == selectedPage) {
                const LONG top = scaledY(g.bounds.top), bottom = scaledY(g.bounds.bottom);
                rounded(dc,{scaledX(g.bounds.left),top,scaledX(g.bounds.right),bottom},
                        MulDiv(13,dpi,96),colors.paper,colors.border);
            }
            if (wizard) {
                constexpr Glyph glyphs[]{Glyph::Grid,Glyph::Open,Glyph::Download,Glyph::Image};
                for (int i=0;i<4;++i) {
                    const int y=130+i*75;
                    const auto x=scaledX(721);
                    rounded(dc,{x,scaledY(y-1),x+dp(43),scaledY(y+42)},dp(10),colors.hover,colors.border);
                    drawIcon(dc,glyphs[i],x+dp(10),scaledY(y+9),dp(23),colors.ink);
                    if (i<3) cs::fill(dc,{x,scaledY(y+70),scaledX(999),scaledY(y+70)+1},colors.border);
                }
                const auto custom=GetDlgItem(window,KeyOpen);
                const auto folder=GetDlgItem(window,Folder);
                rounded(dc,{scaledX(214),scaledY(326),scaledX(438),scaledY(356)},dp(9),colors.back,
                        GetFocus()==custom?colors.accent:colors.border);
                rounded(dc,{scaledX(49),scaledY(594),scaledX(638),scaledY(625)},dp(9),colors.paper,
                        GetFocus()==folder?colors.accent:colors.border);
                drawIcon(dc,Glyph::Folder,scaledX(59),scaledY(602),dp(16),colors.muted);
                cs::fill(dc,{scaledX(486),scaledY(644),scaledX(486)+1,scaledY(666)},colors.border);
                const auto warning=wizardAlertColor();
                rounded(dc,{scaledX(283),scaledY(482),scaledX(669),scaledY(556)},dp(10),wizardAlertBackground(),warning);
                const LONG x=scaledX(299),y=scaledY(505);
                const POINT triangle[]{{x+dp(11),y},{x+dp(22),y+dp(21)},{x,y+dp(21)},{x+dp(11),y}};
                const auto pen=SelectObject(dc,GetStockObject(DC_PEN));
                SetDCPenColor(dc,warning);
                Polyline(dc,triangle,static_cast<int>(std::size(triangle)));
                SelectObject(dc,pen);
                const auto previous=SelectObject(dc,wizardButtonFont);
                putText(dc,L"!",{x,y+dp(4),x+dp(22),y+dp(21)},DT_CENTER|DT_VCENTER|DT_SINGLELINE,warning);
                SelectObject(dc,previous);
            }
            RestoreDC(dc,clip);
        }
}
LRESULT Options::dispatch(UINT msg, WPARAM w, LPARAM l) {
#ifdef CS_UI_FIXTURE
    if (msg==WM_APP+120) { fixtureMaintenanceConsent=w!=0; return 1; }
    if (msg==WM_APP+116) {
        switch (w) {
        case 0:
            layoutTiming={};
            paintTiming={};
            childPaints=childErases=0;
            observedOptions=window;
            redrawHook=SetWindowsHookExW(WH_CALLWNDPROC,countRedraw,nullptr,GetCurrentThreadId());
            return redrawHook!=nullptr;
        case 1: return layoutTiming.calls;
        case 2: return layoutTiming.microseconds();
        case 3: return paintTiming.calls;
        case 4: return paintTiming.microseconds();
        case 5: return childPaints;
        case 6:
            if (redrawHook) UnhookWindowsHookEx(redrawHook);
            redrawHook=nullptr;
            observedOptions=nullptr;
            return childErases;
        case 7: {
            // Inspect the damage in the same dispatch as a wheel step, before Windows consumes it.
            const int before=scroll;
            SendMessageW(window,WM_MOUSEWHEEL,MAKEWPARAM(0,static_cast<WORD>(-120)),0);
            RECT damage{}, client{};
            GetClientRect(window,&client);
            return scroll!=before && GetUpdateRect(window,&damage,FALSE) &&
                damage.top==MulDiv(header,dpi,96) && damage.bottom==MulDiv(pageBottom+2,dpi,96);
        }
        case 8: {
            const auto child=GetDlgItem(window,SectionGeneral+(selectedPage?0:1));
            const auto hidden=SendMessageW(child,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS;
            if (hidden) SendMessageW(child,WM_UPDATEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
            const auto screen=GetDC(window);
            const auto canvas=CreateCompatibleDC(screen);
            const auto bitmap=CreateCompatibleBitmap(screen,512,88);
            if (!canvas || !bitmap) {
                if (canvas) DeleteDC(canvas);
                if (bitmap) DeleteObject(bitmap);
                ReleaseDC(window,screen);
                return 0;
            }
            const auto old=SelectObject(canvas,bitmap);
            DRAWITEMSTRUCT item{};
            item.hwndItem=child;
            item.CtlID=GetDlgCtrlID(child);
            item.hDC=canvas;
            GetClientRect(child,&item.rcItem);
            const int x=MulDiv(3,dpi,96), y=item.rcItem.bottom/2;
            paintButton(item);
            const auto normal=GetPixel(canvas,x,y);
            item.itemState=ODS_FOCUS;
            paintButton(item);
            const auto focused=GetPixel(canvas,x,y);
            item.itemState=0;
            unsigned selected=0;
            for (int tab=SectionGeneral;tab<=SectionMaintenance;++tab) {
                item.CtlID=tab;
                item.hwndItem=GetDlgItem(window,tab);
                GetClientRect(item.hwndItem,&item.rcItem);
                paintButton(item);
                if (GetPixel(canvas,MulDiv(8,dpi,96),MulDiv(4,dpi,96))==colors.selected)
                    selected|=1u<<(tab-SectionGeneral);
            }
            SelectObject(canvas,old);
            DeleteObject(bitmap);
            DeleteDC(canvas);
            ReleaseDC(window,screen);
            if (hidden) SendMessageW(child,WM_UPDATEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS),0);
            return (focused==colors.accent && focused!=normal?1:0) |
                (selected==(1u<<selectedPage)?2:0);
        }
        case 9: {
            const auto child=GetDlgItem(window,wizard?PresetScreens:SectionGeneral);
            SendMessageW(child,WM_MOUSELEAVE,0,0);
            ValidateRect(child,nullptr);
            SendMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(10,10));
            const bool entered=hovered(child) && GetUpdateRect(child,nullptr,FALSE);
            ValidateRect(child,nullptr);
            for (int x=11;x<=50;++x) SendMessageW(child,WM_MOUSEMOVE,0,MAKELPARAM(x,10));
            const bool steady=hovered(child) && !GetUpdateRect(child,nullptr,FALSE);
            SendMessageW(child,WM_MOUSELEAVE,0,0);
            const bool left=!hovered(child) && GetUpdateRect(child,nullptr,FALSE);
            return (entered?1:0)|(steady?2:0)|(left?4:0);
        }
        }
    }
#endif
#ifdef CS_UI_FIXTURE
    if (msg==WM_APP+117) {
        const auto field=GetDlgItem(window,LOWORD(w));
        if (HIWORD(w)==1) { showSuggestions(false); return offered.size(); }
        if (HIWORD(w)==2) return field==recordField;
        BYTE before[256]{},keys[256]{};
        GetKeyboardState(before);
        if (HIWORD(l)&MOD_CONTROL) keys[VK_CONTROL]=0x80;
        if (HIWORD(l)&MOD_SHIFT) keys[VK_SHIFT]=0x80;
        if (HIWORD(l)&MOD_ALT) keys[VK_MENU]=0x80;
        SetKeyboardState(keys);
        const bool used=settingsInput(window,MSG{field,WM_KEYDOWN,LOWORD(l),0});
        SetKeyboardState(before);
        return used;
    }
#endif
    switch (msg) {
    case WM_CREATE:
        dpi = GetDpiForWindow(window);
        paletteChanged();
        if (wizard) buildWizard(); else build();
        layout();
        return 0;
    case WM_APP+30: updatePanel(); return 0;
    case historyStateChanged: if (wizard) updateWizardHistory(); return 0;
    case WM_ACTIVATE:
        if (wizard && LOWORD(w)!=WA_INACTIVE && app.checkHistoryState()) updateWizardHistory();
        break;
    case WM_WINDOWPOSCHANGING: {
        auto pos=reinterpret_cast<WINDOWPOS*>(l);
        if (!(pos->flags&SWP_NOSIZE)) pos->flags|=SWP_NOCOPYBITS;
        break;
    }
    case WM_SIZE: if (w!=SIZE_MINIMIZED && track) layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto size = reinterpret_cast<MINMAXINFO*>(l);
        MONITORINFO monitor{sizeof monitor};
        const bool known = GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor) != FALSE;
        size->ptMinTrackSize = {std::min<LONG>(MulDiv(wizard?904:650,dpi,96),
                known ? monitor.rcWork.right-monitor.rcWork.left : LONG_MAX),
            std::min<LONG>(MulDiv(355,dpi,96),known ? monitor.rcWork.bottom-monitor.rcWork.top : LONG_MAX)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi = HIWORD(w);
        const auto& r = *reinterpret_cast<RECT*>(l);
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        if (fontDpi!=dpi) layout();
        return 0;
    }
    case styledScroll:
        if (reinterpret_cast<HWND>(l)==track) updatePage(static_cast<int>(w));
        return 0;
    case WM_VSCROLL:
        switch (LOWORD(w)) {
        case SB_LINEUP: updatePage(scroll-24); break;
        case SB_LINEDOWN: updatePage(scroll+24); break;
        case SB_PAGEUP: updatePage(scroll-68); break;
        case SB_PAGEDOWN: updatePage(scroll+68); break;
        case SB_TOP: updatePage(0); break;
        case SB_BOTTOM: updatePage(maxScroll); break;
        }
        return 0;
    case WM_MOUSEWHEEL: updatePage(scroll-GET_WHEEL_DELTA_WPARAM(w)/4); return 0;
    case WM_KEYDOWN:
        if (w==VK_PRIOR || w==VK_NEXT) { updatePage(scroll+(w==VK_PRIOR?-70:70)); return 0; }
        break;
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: paletteChanged(); return 0;
    case WM_TIMER: if (w==67) { updatePanel(); return 0; } break;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: paintPage(reinterpret_cast<HDC>(w)); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        HDC paint=dc;
        auto buffer=IsRectEmpty(&ps.rcPaint)?nullptr:BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&paint);
        paintPage(buffer?paint:dc);
        if (buffer) EndBufferedPaint(buffer,TRUE);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_CTLCOLORBTN: case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        auto dc = reinterpret_cast<HDC>(w);
        const auto child=reinterpret_cast<HWND>(l);
        const int id=GetDlgCtrlID(child);
        SetTextColor(dc, wizard && (id==-3 || !IsWindowEnabled(child))?colors.muted:colors.ink);
        const bool captureActive=recordField && child==recordField;
        const bool captureField=wizard && id==KeyOpen;
        SetBkColor(dc,captureActive?recordColor:captureField?colors.back:colors.paper);
        return reinterpret_cast<LRESULT>(captureActive?recordBrush:captureField?backdrop:paper);
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (wizard && item.CtlID==HistoryIndicator) paintHistoryIndicator(item,app.clipboardHistoryState(),colors,font,dpi);
        else if (wizard && item.CtlID==WizardShortcut) paintWizardHotkey(item);
        else if (item.CtlType == ODT_COMBOBOX) paintComboItem(item);
        else if (item.CtlType==ODT_LISTBOX && item.hwndItem==suggestions) {
            if (item.itemID==static_cast<UINT>(-1) || item.itemID>=offered.size()) return TRUE;
            const bool selected=(item.itemState&ODS_SELECTED)!=0;
            cs::fill(item.hDC,item.rcItem,selected?colors.selected:colors.paper);
            auto old=SelectObject(item.hDC,font);
            auto r=item.rcItem;
            r.left+=MulDiv(7,dpi,96);
            putText(item.hDC,nameHint(offered[item.itemID]),r,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS,colors.ink);
            SelectObject(item.hDC,old);
        } else paintButton(item);
        return TRUE;
    }
    case WM_MEASUREITEM: {
        auto item = reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (item->CtlType==ODT_LISTBOX && item->CtlID==NameSuggestions) { item->itemHeight=MulDiv(27,dpi,96); return TRUE; }
        if (item->CtlType == ODT_COMBOBOX) { item->itemHeight = MulDiv(25,dpi,96); return TRUE; }
        break;
    }
    case WM_COMMAND:
        if (wizard) {
            const auto id=LOWORD(w), notification=HIWORD(w);
            if (notification==CBN_SELCHANGE && id==Theme) {
                draft.theme=static_cast<int>(SendDlgItemMessageW(window,Theme,CB_GETCURSEL,0,0));
                paletteChanged();
                return 0;
            }
            if ((id==Folder || id==KeyOpen) && (notification==EN_SETFOCUS || notification==EN_KILLFOCUS))
                InvalidateRect(window,nullptr,FALSE);
            if (notification==BN_CLICKED) {
                if (id>=PresetRegular && id<=PresetCustom) {
                    selectWizardChoice(PresetRegular,PresetCustom,id);
                    setWizardPreset(id);
                }
                if (id>=ShortcutStandard && id<=ShortcutCustom) {
                    endRecord();
                    selectWizardChoice(ShortcutStandard,ShortcutCustom,id);
                }
                if (id==SaveManual || id==SaveAutomatic) selectWizardChoice(SaveManual,SaveAutomatic,id);
                if (id==AutoImages || id==AutoText || id==SaveManual || id==SaveAutomatic)
                    selectWizardChoice(PresetRegular,PresetCustom,PresetCustom);
                if (id==SystemSettings) app.openHistorySettings(window);
                if (id==Browse) browse();
                if (id==WizardEditKey) {
                    auto field=GetDlgItem(window,KeyOpen);
                    if (IsWindowEnabled(field)) {
#ifndef CS_UI_FIXTURE
                        SetFocus(field);
#endif
                        beginRecord(field);
                    }
                }
                if (id==Confirm || id==IDOK) { finishWizard(false); return 0; }
                if (id==WizardSkip) { finishWizard(true); return 0; }
                syncWizard();
            }
            return 0;
        }
        if (HIWORD(w) == EN_CHANGE || HIWORD(w) == CBN_SELCHANGE) {
            if (LOWORD(w) == Folder || LOWORD(w) == Pattern || LOWORD(w) == Layout) updateTree();
            if (LOWORD(w) == LogFolder && !loading)
                draft.logFolder = controlText(GetDlgItem(window,LogFolder));
            return 0;
        }
        if (HIWORD(w) == BN_CLICKED) {
            const auto id=LOWORD(w);
            if (id>=NameDate && id<=NameDefault) { insertName(id-NameDate); return 0; }
            if ((id>=KeyReset && id<KeyReset+static_cast<int>(KeyCount)) || (id>KeyOff && id<KeyOff+static_cast<int>(KeyCount))) {
                endRecord();
                const bool reset=id<KeyOff;
                const auto index=id-(reset?KeyReset:KeyOff);
                draft.keys[index]=reset?Settings::defaults().keys[index]:Key{};
                SetDlgItemTextW(window,KeyOpen+index,keyLabel(draft.keys[index]).c_str());
                return 0;
            }
            if (LOWORD(w) >= SectionGeneral && LOWORD(w) <= SectionMaintenance) {
                const int next=LOWORD(w)-SectionGeneral;
                if (next==selectedPage) { updatePage(0); return 0; }
                InvalidateRect(GetDlgItem(window,SectionGeneral+selectedPage),nullptr,FALSE);
                selectedPage=next;
                InvalidateRect(GetDlgItem(window,SectionGeneral+selectedPage),nullptr,FALSE);
                if (selectedPage!=8) KillTimer(window,67);
                updatePage(0,true);
                if (selectedPage == 4) memoryStats();
                if (selectedPage == 5) diagnostics();
                if (selectedPage == 8) updatePanel();
                if (selectedPage == 9) maintenanceInfo();
                return 0;
            }
            switch (LOWORD(w)) {
            case WizardAgain: {
                const auto target=owner;
                DestroyWindow(window);
                PostMessageW(target,setupAction,0,0);
                return 0;
            }
            case IDOK: case Confirm: apply(true); return 0;
            case IDCANCEL: case Cancel: DestroyWindow(window); return 0;
            case Apply: apply(false); return 0;
            case Browse: browse(); return 0;
            case UpdateCheck: app.checkUpdates(); updatePanel(); return 0;
            case UpdateDownload: app.downloadUpdate(); updatePanel(); return 0;
            case UpdatePage: app.openRelease(); return 0;
            case UpdateCancel: app.cancelUpdates(); return 0;
            case UpdateInstall: app.openUpdatePackage(); updatePanel(); return 0;
            case UpdateFolder: app.openUpdateFolder(); return 0;
            case ResetGeometry:
                draft.compactWidth=520; draft.compactHeight=462;
                draft.compactPosition=false;
                SetDlgItemTextW(window,ResetGeometry,tr(S::ResetPending));
                InvalidateRect(GetDlgItem(window,ResetGeometry),nullptr,FALSE);
                return 0;
            case Reset: case MaintainClear: case MaintainReset: case MaintainKeep: case MaintainPurge:
                maintenanceCommand(LOWORD(w)); return 0;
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
    case WM_DESTROY: endRecord(); PostMessageW(owner,settingsGone,0,0); return 0;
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
#ifdef CS_UI_FIXTURE
        if (state->wizard && msg==WM_COMMAND) {
            SetDlgItemTextW(window,KeyStatus,errorText().c_str());
            return 0;
        }
#endif
        MessageBoxW(window, errorText().c_str(), tr(S::SettingsErrorTitle), MB_OK | MB_ICONWARNING);
        return msg == WM_CREATE ? -1 : 0;
    }
}
HWND Options::create(HWND owner,App& app,bool wizard) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = procedure;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"ClipboardSaver.Settings";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(cls.hInstance, MAKEINTRESOURCEW(resourceIcon));
    RegisterClassW(&cls);
    auto state=std::make_unique<Options>(owner,app,wizard);
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(IsWindowVisible(owner) ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST) :
        MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &monitor);
    UINT dpi = IsWindowVisible(owner) ? GetDpiForWindow(owner) : GetDpiForSystem();
    RECT bounds{0,0,MulDiv(wizard?wizardWidth:752,dpi,96),MulDiv(wizard?wizardHeight:581,dpi,96)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX |
        WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    AdjustWindowRectExForDpi(&bounds, style, FALSE, WS_EX_CONTROLPARENT, dpi);
    auto width = std::min(bounds.right - bounds.left, monitor.rcWork.right - monitor.rcWork.left);
    auto height = std::min(bounds.bottom - bounds.top, monitor.rcWork.bottom - monitor.rcWork.top);
    int x = monitor.rcWork.left + std::max(0L, (monitor.rcWork.right - monitor.rcWork.left - width) / 2);
    int y = monitor.rcWork.top + std::max(0L, (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2);
    DWORD ex=WS_EX_CONTROLPARENT;
#ifdef CS_UI_FIXTURE
    if (fixtureDwm()) ex|=WS_EX_NOACTIVATE;
#endif
    auto window=CreateWindowExW(ex,cls.lpszClassName,tr(wizard?S::SetupTitle:S::SettingsTitle),
        style, x, y, width, height, owner, nullptr, cls.hInstance, &state);
    if (window) {
        #ifdef CS_UI_FIXTURE
        if (fixtureDwm())
            SetWindowPos(window,HWND_TOPMOST,x,y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        else SetWindowPos(window,nullptr,-30000,-30000,0,0,SWP_NOZORDER|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        #else
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
        const auto first=wizard?GetNextDlgTabItem(window,nullptr,FALSE):GetDlgItem(window,SectionGeneral);
        if (first) SetFocus(first);
        #endif
    }
    return window;
}
}
HWND createSettings(HWND owner,App& app,bool wizard) { return Options::create(owner,app,wizard); }
bool settingsInput(HWND hwnd,const MSG& msg) { return Options::handleInput(hwnd,msg); }
}
