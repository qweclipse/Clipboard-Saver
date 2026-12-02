#include "app.h"
#include <shellapi.h>
#include <windowsx.h>
#include <sddl.h>
#include <shellscalingapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <uxtheme.h>

namespace cs {
namespace {
HWND hookTarget{};
bool swallowed{}, capturingShortcut{};
#ifdef CS_UI_FIXTURE
LARGE_INTEGER compactPhases[6]{};
void markCompactPhase(bool compact,size_t phase) {
    if (compact) QueryPerformanceCounter(&compactPhases[phase]);
}
#endif
UINT heldModifiers() {
    UINT mods = 0;
    if (GetKeyState(VK_CONTROL) < 0) mods |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) mods |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) < 0) mods |= MOD_SHIFT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) mods |= MOD_WIN;
    return mods;
}
bool down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
std::wstring mutexName() {
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) fail(tr(S::OpenToken));
    Handle handle(token);
    DWORD size{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    if (!GetTokenInformation(token, TokenUser, data.data(), size, &size)) fail(tr(S::UserId));
    wchar_t* sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &sid))
        fail(tr(S::InstanceId));
    auto cleanup = std::unique_ptr<wchar_t, decltype(&LocalFree)>(sid, LocalFree);
    #ifdef CS_UI_FIXTURE
    return L"Local\\ClipboardSaver.UiFixture." + std::wstring(sid);
#else
    return L"Local\\ClipboardSaver." + std::wstring(sid);
#endif
}
bool processMatches(HANDLE process,const wchar_t* expected) {
    std::wstring path(32768,L'\0');
    DWORD size=static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process,0,path.data(),&size)) return false;
    path.resize(size);
    const auto target=fs::path(expected).lexically_normal();
    return target.is_absolute() && CompareStringOrdinal(path.c_str(),-1,target.c_str(),-1,TRUE)==CSTR_EQUAL;
}
}

LRESULT CALLBACK App::keyboardProc(int code, WPARAM message, LPARAM data) {
    if (code==HC_ACTION) {
        const auto& event = *reinterpret_cast<KBDLLHOOKSTRUCT*>(data);
        if (event.vkCode == 'V' && !(event.flags & LLKHF_INJECTED)) {
            if (message == WM_KEYUP || message == WM_SYSKEYUP) {
                if (swallowed) {
                    swallowed = false;
                    return 1;
                }
            } else if (swallowed) return 1;
            else if (!capturingShortcut && !down('V') && (down(VK_LWIN) || down(VK_RWIN)) &&
                     !down(VK_CONTROL) && !down(VK_MENU) && !down(VK_SHIFT)) {
                // Windows has already received Win-down. A neutral key pair prevents a lone-Win gesture.
                INPUT neutral[2]{};
                neutral[0].type=neutral[1].type=INPUT_KEYBOARD;
                neutral[0].ki.wVk=neutral[1].ki.wVk=0xff;
                neutral[1].ki.dwFlags=KEYEVENTF_KEYUP;
                const auto sent=SendInput(2,neutral,sizeof(INPUT));
                if (sent==2 && PostMessageW(hookTarget,compactAction,0,0)) {
                    swallowed = true;
                    return 1;
                }
                if (sent==1) SendInput(1,neutral+1,sizeof(INPUT));
                if (sent!=2) PostMessageW(hookTarget,compactAction,1,0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}
bool App::registerShortcut(int index,const Settings& value) {
    auto key=value.keys[index];
    if (!key.vk) return false;
    if (RegisterHotKey(window, 10 + index, key.mods | MOD_NOREPEAT, key.vk)) {
        journalEvent(LogLevel::Info, "Hotkey", "Registration successful");
        return true;
    }
    journalEvent(LogLevel::Warn, "Hotkey", "Registration failed", GetLastError());
    return false;
}
void App::configureHotkeys() {
    bool conflict = false;
    for (int i : {OpenKey, QuickKey, PauseKey}) {
        hotkeys[i] = registerShortcut(i, settings);
        conflict |= settings.keys[i].vk && !hotkeys[i];
    }
    if (settings.replaceWinV) {
        hookTarget = window;
        hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
        if (!hook) {
            journalEvent(LogLevel::Warn, "Hotkey", "Win+V hook unavailable", GetLastError());
            conflict = true;
        } else journalEvent(LogLevel::Info, "Hotkey", "Win+V replacement enabled");
    }
    if (conflict) setStatus(tr(S::HotkeyUnavailable));
}
void App::recordShortcut(bool active) {
    if (recordingShortcut==active) return;
    recordingShortcut=capturingShortcut=active;
#ifndef CS_UI_FIXTURE
    for (int i : {OpenKey,QuickKey,PauseKey}) {
        if (!hotkeys[i]) continue;
        if (active) UnregisterHotKey(window,10+i);
        else if (!quitting) hotkeys[i]=registerShortcut(i,settings);
    }
#endif
}
bool App::applied(const Settings& value,std::wstring& error) {
    const auto old = settings;
    bool changed[KeyCount]{};
    HHOOK newHook{};
    bool runChanged = false;
#ifdef CS_UI_FIXTURE
    const bool isolated=config.parent_path().filename()==L"QaConfig";
#else
    constexpr bool isolated=false;
#endif
    try {
        rejectRemote(value.folder);
        if (!value.logFolder.empty()) rejectRemote(value.logFolder);
        try { treePreview(value); }
        catch (...) {
            journalEvent(LogLevel::Warn,"Storage","The naming template was rejected");
            throw;
        }
        for (int i=0;i<KeyCount;++i) {
            const auto key=value.keys[i];
            if (!key.vk && !key.mods && i!=OpenKey) continue;
            if (!validShortcut(key)) {
                journalEvent(LogLevel::Warn,"Hotkey","The shortcut was invalid");
                throw Error(tr(S::KeyReserved));
            }
            for (int j=0;j<i;++j) if (key==value.keys[j]) {
                journalEvent(LogLevel::Warn,"Hotkey","Duplicate shortcuts were rejected");
                throw Error(tr(S::HotkeyDuplicate));
            }
        }
#ifdef CS_UI_FIXTURE
        if (fixtureHotkeys) {
#endif
        for (int i : {OpenKey, QuickKey, PauseKey}) {
            changed[i]=old.keys[i]!=value.keys[i] || (value.keys[i].vk && !hotkeys[i]);
            if (changed[i] && hotkeys[i]) {
                UnregisterHotKey(window, 10 + i);
                hotkeys[i] = false;
            }
        }
        for (int i : {OpenKey,QuickKey,PauseKey}) if (changed[i] && value.keys[i].vk) {
            hotkeys[i]=registerShortcut(i,value);
            if (!hotkeys[i]) throw Error(tr(S::HotkeyBusy) + keyLabel(value.keys[i]) + L".");
        }
        if (value.keys[SaveKey].vk && old.keys[SaveKey]!=value.keys[SaveKey]) {
            auto key = value.keys[SaveKey];
            constexpr int availableCheck = 20;
            if (!RegisterHotKey(window, availableCheck, key.mods | MOD_NOREPEAT, key.vk)) {
                journalEvent(LogLevel::Warn, "Hotkey", "Local shortcut conflicts with a global shortcut", GetLastError());
                throw Error(tr(S::HotkeyBusy) + keyLabel(key) + L".");
            }
            UnregisterHotKey(window, availableCheck);
        }
#ifdef CS_UI_FIXTURE
        }
#else
        if (value.replaceWinV && !hook) {
            hookTarget = window;
            newHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
            if (!newHook) {
                journalEvent(LogLevel::Warn, "Hotkey", "Win+V hook unavailable", GetLastError());
                throw Error(tr(S::WinVUnavailable));
            }
        }
        #endif
        if (old.autorun!=value.autorun
#ifdef CS_UI_FIXTURE
            && isolated
#endif
        ) {
            setAutorun(value.autorun,isolated);
            runChanged=true;
        }
        value.save(config);
    } catch (...) {
        journalEvent(LogLevel::Warn, "Settings", "Settings were not applied");
        error = errorText();
        if (runChanged) {
            try { setAutorun(old.autorun,isolated); } catch (...) { error += tr(S::AutorunRollbackFailed); }
        }
        if (newHook) UnhookWindowsHookEx(newHook);
        for (int i : {OpenKey, QuickKey, PauseKey}) if (changed[i]) {
            if (hotkeys[i]) UnregisterHotKey(window, 10 + i);
            hotkeys[i] = false;
        }
        for (int i : {OpenKey, QuickKey, PauseKey}) if (changed[i]) hotkeys[i] = registerShortcut(i, old);
        return false;
    }
    if (!value.replaceWinV && hook) {
        UnhookWindowsHookEx(hook);
        hook = nullptr;
        swallowed = false;
    }
    if (newHook) hook = newHook;
    if (autoCapture) autoCapture->cancel();
    observed=clipboardMoment();
    if (old.automatic != value.automatic) paused = false;
    settings = value;
    settingsReadable=true;
    cancelChoice();
    cancelPaste();
    if (compact && settings.lockCompactSize!=old.lockCompactSize) {
        auto style=GetWindowLongPtrW(window,GWL_STYLE)&~(WS_THICKFRAME|WS_BORDER);
        SetWindowLongPtrW(window,GWL_STYLE,style|(settings.lockCompactSize?WS_BORDER:WS_THICKFRAME));
        SetWindowPos(window,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    }
    settings.schema=Settings::currentSchema;
    if (old.schema<Settings::currentSchema) journalEvent(LogLevel::Info,"ConfigurationMigration","Settings saved in the current format");
    closeHover();
    if (old.logging != value.logging || old.logLevel != value.logLevel || old.logFolder != value.logFolder)
        configureAppJournal();
    journalEvent(LogLevel::Debug, "Settings", "Configuration applied");
    if (old.replaceWinV != value.replaceWinV) {
        if (value.replaceWinV) journalEvent(LogLevel::Info, "Hotkey", "Win+V replacement enabled");
        else journalEvent(LogLevel::Info, "Hotkey", "Win+V replacement disabled");
    }
    if (old.automatic != value.automatic) {
        if (value.automatic) journalEvent(LogLevel::Info, "Application", "Automatic mode enabled");
        else journalEvent(LogLevel::Info, "Application", "Manual mode enabled");
    }
    if (old.theme != value.theme) {
        if (value.theme == 1) journalEvent(LogLevel::Info, "Appearance", "Theme: light");
        else if (value.theme == 2) journalEvent(LogLevel::Info, "Appearance", "Theme: dark");
        else journalEvent(LogLevel::Info, "Appearance", "Theme: system");
    }
    if (old.uiLanguage != value.uiLanguage) {
        setLanguage(static_cast<Language>(value.uiLanguage));
        localize();
        if (language() == Language::English) journalEvent(LogLevel::Info, "Localization", "Language: en-US");
        else journalEvent(LogLevel::Info, "Localization", "Language: ru-RU");
    }
    if (settings.cache != old.cache || settings.memory != old.memory) {
        cancelView();
        for (auto& row : rows) row.previewDeferred = false;
        searchItems();
        SetTimer(window, viewTimer, 45, nullptr);
    }
    updateTheme();
    trimCache();
    updateTray(false);
    setStatus(settings.automatic && !settings.images && !settings.text?tr(S::AutoNoFormats):L"");
    return true;
}
void App::changeMode(bool automatic) {
    if (settings.automatic == automatic) return;
    auto value = settings;
    value.automatic = automatic;
    std::wstring error;
    if (!applied(value, error)) setStatus(error);
}
void App::togglePause() {
    if (!settings.automatic) {
        setStatus(tr(S::PauseAutoOnly));
        return;
    }
    paused = !paused;
    if (paused) journalEvent(LogLevel::Info, "Application", "Automatic saves paused");
    else journalEvent(LogLevel::Info, "Application", "Automatic saves resumed");
    if (autoCapture) autoCapture->cancel();
    observed=clipboardMoment();
    updateTray(false);
    setStatus(paused ? tr(S::AutoPaused) : tr(S::AutoResumed));
}

void App::initialize() {
    dpi = GetDpiForWindow(window);

#ifdef CS_UI_FIXTURE
    const auto fixtureFolder=fs::path(modulePath()).parent_path();
    config=(fs::is_regular_file(fixtureFolder/L"installed.flag")?fixtureFolder/L"QaConfig":fixtureFolder)/L"ClipboardSaver.ini";
    wchar_t initialHistory[2]{};
    if (GetEnvironmentVariableW(L"CS_FIXTURE_HISTORY",initialHistory,2)==1 && initialHistory[0]==L'0')
        fixtureHistoryState=HistoryState::Disabled;
#else
    config = settingsPath(&portableFallback);
#endif
    try { settings = Settings::load(config); }
    catch (...) { settings = Settings::defaults(); settingsReadable=false; }
#ifdef CS_UI_FIXTURE
    if (config.parent_path().filename()==L"QaConfig") settings.autorun=autorunEnabled(true);
#else
    settings.autorun = autorunEnabled();
#endif
    setLanguage(static_cast<Language>(settings.uiLanguage));
    worker = std::make_unique<Worker>(window, config.parent_path() / L"SavedIndex.tsv");
    attachJournal([sink = worker.get()](std::function<void()> write) {
        return sink->enqueue(Worker::Journal, [write = std::move(write)](FileSaver&, const Worker::Sink&) { write(); });
    });
    configureAppJournal();
    journalEvent(LogLevel::Info, "Application", "Clipboard Saver " CS_VERSION " started");
    if (settingsReadable && settings.schema<Settings::currentSchema && fs::is_regular_file(config))
        journalEvent(LogLevel::Info,"ConfigurationMigration","Legacy configuration loaded; new defaults are available");
    const auto os = utf8(windowsBuild());
    journalEvent(LogLevel::Info, "Platform", "Windows build and architecture checked");
    journalEvent(LogLevel::Info, "Platform", os.c_str());
    if (settingsReadable) journalEvent(LogLevel::Info, "Settings", "Configuration loaded");
    else journalEvent(LogLevel::Warn, "Settings", "Configuration unavailable; defaults loaded");
    if (language() == Language::English) journalEvent(LogLevel::Info, "Localization", "Language: en-US");
    else journalEvent(LogLevel::Info, "Localization", "Language: ru-RU");
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resourceIcon));
    if (!icon) {
        journalEvent(LogLevel::Warn, "Resources", "Application icon unavailable", GetLastError());
        icon = LoadIconW(nullptr, IDI_APPLICATION);
    }
    SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
    SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
    const DWORD button = WS_TABSTOP | BS_OWNERDRAW;
    control(window, WC_BUTTONW, tr(S::Manual), button, Manual);
    control(window, WC_BUTTONW, tr(S::Automatic), button, Automatic);
    edit = control(window, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, SearchBox);
    SetWindowSubclass(edit,searchProc,1,reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(edit, EM_SETLIMITTEXT, 180, 0);
    const auto cue = std::wstring(tr(S::Search));
    SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    control(window, WC_BUTTONW, tr(S::Refresh), button, Refresh);
    control(window, WC_BUTTONW, tr(S::Settings), button, SettingsButton);
    constexpr S categories[]{S::All, S::Images, S::Text, S::Favorites, S::Recent};
    for (int i = All; i <= Recent; ++i)
        control(window, WC_BUTTONW, tr(categories[i - All]), button, i);
    list = control(window, WC_LISTBOXW, L"", WS_TABSTOP | LBS_NOTIFY |
        LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT, List);
    SetWindowSubclass(list, listProc, 1, reinterpret_cast<DWORD_PTR>(this));
    scrollbar=control(window,WC_SCROLLBARW,L"",SBS_VERT|WS_TABSTOP,Scrollbar);
    tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
        0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
    for (HWND child : {GetDlgItem(window,Refresh),list}) {
        TOOLINFOW tool{sizeof tool,TTF_IDISHWND|TTF_SUBCLASS,window,reinterpret_cast<UINT_PTR>(child)};
        tool.lpszText=LPSTR_TEXTCALLBACKW;
        SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
    status = control(window, WC_STATICW, L"", SS_LEFT | SS_ENDELLIPSIS, Status);
    control(window, WC_STATICW, L"", SS_OWNERDRAW, HistoryIndicator);
    HWND system=control(window,WC_BUTTONW,tr(S::HistoryEnable),button,SystemSettings);
    ShowWindow(system,SW_HIDE);
#ifndef CS_UI_FIXTURE
    try {
        enabledSubscription=dt::Clipboard::HistoryEnabledChanged([target=window](auto const&,auto const&) {
            PostMessageW(target,historyStateChanged,0,0);
        });
        enabledEvents=true;
    } catch (const winrt::hresult_error& error) {
        journalEvent(LogLevel::Warn,"History","Could not subscribe to history state changes",static_cast<DWORD>(error.code().value));
    }
#endif
    checkHistoryState();
    readFavorites();
    observed=clipboardMoment();
#ifndef CS_UI_FIXTURE
    if (!AddClipboardFormatListener(window)) {
        journalEvent(LogLevel::Warn, "Clipboard", "Registering clipboard events failed", GetLastError());
        setStatus(tr(S::ClipboardEventsFailed));
    }
#endif
#ifdef CS_UI_FIXTURE
    trayAdded=true;
#else
    configureHotkeys();
    trayAdded=updateTray(true);
#endif
    if (portableFallback) {
        setStatus(tr(S::PortableFallback));
        if (settings.startTray && settings.notice) updateTray(false,tr(S::PortableFallback),true);
    }
    updateTheme();
    layout();
}
void App::localize() {
    toolbarWidths[0]=0;
    SetWindowTextW(window, tr(S::AppTitle));
    constexpr std::pair<int, S> labels[]{
        {Manual, S::Manual}, {Automatic, S::Automatic}, {Refresh, S::Refresh}, {SettingsButton, S::Settings},
        {All, S::All}, {Images, S::Images}, {Text, S::Text}, {Favorites, S::Favorites}, {Recent, S::Recent},
        {SystemSettings, S::HistoryEnable}
    };
    for (auto [id, label] : labels) SetDlgItemTextW(window, id, tr(label));
    SetDlgItemTextW(window,HistoryIndicator,tr(historyStateLabel(historyState)));
    SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(S::Search)));
    rebuildList();
    layout();
}
void App::configureAppJournal() {
#ifdef CS_UI_FIXTURE
    configureJournal(settings,config.parent_path()/L"logs");
#else
    configureJournal(settings);
#endif
}
void App::teardown() {
    quitting = true;
    cancelPaste();
    closePreview();
    closeTrayMenu();
    stopUpdates();
    autoCapture.reset();
#ifndef CS_UI_FIXTURE
    RemoveClipboardFormatListener(window);
#endif
    if (historyEvents) {
        try { dt::Clipboard::HistoryChanged(historySubscription); } catch (...) {}
    }
    if (enabledEvents) {
        try { dt::Clipboard::HistoryEnabledChanged(enabledSubscription); } catch (...) {}
    }
    if (history) {
        try { history.Cancel(); } catch (...) {}
        history = nullptr;
    }
    if (hook) UnhookWindowsHookEx(hook);
    for (int i : {OpenKey, QuickKey, PauseKey}) if (hotkeys[i]) UnregisterHotKey(window, 10 + i);
    #ifndef CS_UI_FIXTURE
    if (trayAdded) {
        NOTIFYICONDATAW notify{sizeof notify};
        notify.hWnd = window;
        notify.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &notify);
    }
    #endif
    journalEvent(LogLevel::Info, "Application", "Clipboard Saver stopped");
    attachJournal({});
    worker.reset();
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    if (pane) DeleteObject(pane);
    if (backBrush) DeleteObject(backBrush);
}
bool App::updateTray(bool add, const wchar_t* notice, bool warning) {
    #ifdef CS_UI_FIXTURE
    (void)add; (void)notice; (void)warning;
    return true;
    #else
    if (!add && !trayAdded) return false;
    NOTIFYICONDATAW notify{sizeof notify};
    notify.hWnd = window;
    notify.uID = 1;
    notify.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    notify.uCallbackMessage = trayMessage;
    notify.hIcon = icon;
    const wchar_t* mode = paused ? tr(S::ModePausedShort) : settings.automatic ? tr(S::ModeAutoShort) : tr(S::ModeManualShort);
    swprintf_s(notify.szTip, L"Clipboard Saver — %s", mode);
    if (notice) {
        notify.uFlags |= NIF_INFO;
        wcsncpy_s(notify.szInfo, notice, _TRUNCATE);
        wcscpy_s(notify.szInfoTitle, L"Clipboard Saver");
        notify.dwInfoFlags = warning ? NIIF_WARNING : NIIF_INFO;
    }
    bool result = Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &notify) != FALSE;
    if (!result) journalEvent(LogLevel::Warn, "Tray", "Shell notification operation failed", GetLastError());
    if (add && result) {
        notify.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &notify);
    }
    return result;
    #endif
}
void App::setStatus(std::wstring_view message) {
    if (message.empty() && portableFallback) message=tr(S::PortableFallback);
    std::wstring label(message);
    SetWindowTextW(status, label.c_str());
    KillTimer(window,compactNoticeTimer);
    if (compact && !message.empty()) {
        SetWindowPos(status,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        SetTimer(window,compactNoticeTimer,4500,nullptr);
    } else ShowWindow(status,message.empty()?SW_HIDE:SW_SHOWNA);
}
void App::setSource(S value) {
    sourceStatus = value;
    setStatus({});
}
std::wstring App::diagnosticInfo() const {
    const auto log = inspectJournal();
    const auto state = [](bool value) { return tr(value ? S::Available : S::Unavailable); };
    std::wstring result = std::wstring(tr(S::AppTitle)) + L" " + version + L"\r\n" + windowsBuild();
    result += L"\r\n" + std::wstring(tr(S::InterfaceLanguage)) + L"  " +
        (language() == Language::English ? L"en-US" : L"ru-RU");
    result += L"\r\n" + std::wstring(tr(S::Theme)) + L"  " +
        tr(settings.theme == 1 ? S::LightTheme : settings.theme == 2 ? S::DarkTheme : S::SystemTheme);
    result += L"\r\n" + std::wstring(tr(S::SaveMode)) + L"  " +
        tr(paused ? S::ModePausedShort : settings.automatic ? S::AutoMode : S::ManualMode);
    result += L"\r\n" + std::wstring(tr(S::DiagHistory)) + L"  " + tr(sourceStatus);
    result += L"\r\n" + std::wstring(tr(S::Shortcuts)) + L"  " + state(hotkeys[OpenKey] && (!settings.keys[QuickKey].vk || hotkeys[QuickKey]) &&
        (!settings.keys[PauseKey].vk || hotkeys[PauseKey]));
    result += L"\r\nWin+V  " + std::wstring(tr(hook ? S::Available : settings.replaceWinV ? S::Unavailable : S::Off));
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof memory};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof memory)) {
        result += tr(S::WorkingSetPrefix) + std::to_wstring(memory.WorkingSetSize / 1024) + L" KiB";
        result += tr(S::PrivateBytesPrefix) + std::to_wstring(memory.PrivateUsage / 1024) + L" KiB";
    }
    DWORD handles{};
    if (GetProcessHandleCount(GetCurrentProcess(), &handles))
        result += L"\r\n" + std::wstring(tr(S::HandleCount)) + L"  " + std::to_wstring(handles);
    Handle processes(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W process{sizeof process};
    if (processes && Process32FirstW(processes.value, &process)) do {
        if (process.th32ProcessID == GetCurrentProcessId()) {
            result += L"\r\n" + std::wstring(tr(S::ThreadCount)) + L"  " + std::to_wstring(process.cntThreads);
            break;
        }
    } while (Process32NextW(processes.value, &process));
    if (!log.lastError.empty()) result += L"\r\n" + std::wstring(tr(S::LastTechnicalError)) + L"  " + log.lastError;
    return result;
}
bool App::copyDiagnostics(HWND owner) {
    if (!copyDiagnosticText(owner, diagnosticInfo())) return false;
    observed=clipboardMoment();
    journalEvent(LogLevel::Info, "Diagnostics", "Technical summary copied with clipboard exclusion markers");
    return true;
}
void App::show(bool useCompact) {
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,0);
#endif
    cancelChoice();
    cancelPaste();
    closeHover();
    const auto active=GetForegroundWindow();
    if (useCompact && !compact && active==window) pasteTarget={};
    if (active!=window && !popupForeground(active)) {
        pasteTarget=PasteTarget::capture(active);
        if (useCompact) journalEvent(LogLevel::Debug,"Paste",pasteTarget.window?
            "Captured a paste target":"No reliable paste target");
    }
    if (settingsWindow) {
#ifndef CS_UI_FIXTURE
        ShowWindow(settingsWindow, SW_RESTORE);
        SetForegroundWindow(settingsWindow);
#endif
        return;
    }
#ifndef CS_UI_FIXTURE
    if (IsWindowVisible(window) && IsIconic(window)) ShowWindow(window, SW_RESTORE);
#endif
    RECT previous{};
    GetClientRect(window,&previous);
    const auto previousDpi=dpi;
    const bool changedMode=compact!=useCompact;
    const bool wasVisible=IsWindowVisible(window)!=FALSE;
    preparingWindow=true;
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,1);
#endif
    if (changedMode && useCompact) {
        GetWindowRect(window,&regular);
        compact=true;
        SetWindowLongPtrW(window,GWL_STYLE,WS_POPUP|WS_CLIPCHILDREN|WS_CLIPSIBLINGS|
            (settings.lockCompactSize?WS_BORDER:WS_THICKFRAME));
    } else if (changedMode) {
        compact=false;
        SetWindowLongPtrW(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
        SetWindowPos(window, HWND_NOTOPMOST, regular.left, regular.top, regular.right - regular.left,
                     regular.bottom - regular.top, SWP_FRAMECHANGED|SWP_NOOWNERZORDER|SWP_NOACTIVATE);
    }
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,2);
#endif
    if (compact && (!wasVisible || changedMode)) placeCompact(changedMode);
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,3);
#endif
#ifndef CS_UI_FIXTURE
    if (!useCompact && !IsWindowVisible(window)) {
        MONITORINFO info{sizeof info};
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
        RECT current{};
        GetWindowRect(window, &current);
        const auto area = info.rcWork;
        LONG width = std::min(current.right - current.left, area.right - area.left);
        LONG height = std::min(current.bottom - current.top, area.bottom - area.top);
        SetWindowPos(window, nullptr, std::clamp(current.left, area.left, area.right - width),
            std::clamp(current.top, area.top, area.bottom - height), width, height,
            SWP_NOZORDER | SWP_NOACTIVATE);
    }
#endif
    preparingWindow=false;
    checkHistoryState();
    const bool reuseHistory=wasVisible && !changedMode && historyAvailable && !historyDirty &&
        historyEvents && enabledEvents;
    if (compact && !reuseHistory && (!wasVisible || changedMode)) {
        visible.clear();
        SendMessageW(list,LB_RESETCONTENT,0,0);
        setSource(S::HistoryLoading);
    }
    if (compact && category!=All) {
        category=All;
        if (reuseHistory) rebuildList();
    }
    RECT current{};
    GetClientRect(window,&current);
    if (changedMode || dpi!=previousDpi || !EqualRect(&previous,&current)) layout();
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,4);
#endif
#ifndef CS_UI_FIXTURE
    if (!IsWindowVisible(window)) ShowWindow(window,SW_SHOWNORMAL);
    SetForegroundWindow(window);
    SetFocus(list);
#else
    if (fixtureDwm())
        SetWindowPos(window,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    else SetWindowPos(window,nullptr,-30000,-30000,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
#endif
    if (historyState!=HistoryState::Enabled) refreshHistory();
    if (!wasVisible || changedMode)
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);
#ifdef CS_UI_FIXTURE
    markCompactPhase(useCompact,5);
#endif
    if (historyState==HistoryState::Enabled && (!compact || !reuseHistory)) PostMessageW(window,historyOpen,0,0);
}
void App::hide() {
    closePreview();
    cancelChoice();
    scroll.jump(scroll.position);
    KillTimer(window,scrollTimer);
    if (settingsWindow) DestroyWindow(settingsWindow);
    ShowWindow(window, SW_HIDE);
    KillTimer(window,compactNoticeTimer);
    cancelView();
    if (settings.clearCache) {
        rows.clear();
        visible.clear();
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        historyAvailable=false;
    }
}
void App::openSettings() {
    if (settingsWindow) {
#ifndef CS_UI_FIXTURE
        SetForegroundWindow(settingsWindow);
#endif
        return;
    }
    menuOpen = true;
    settingsWindow = createSettings(window, *this);
    menuOpen = false;
}
void App::openSetup() {
    if (settingsWindow) return;
    menuOpen=true;
    checkHistoryState();
    settingsWindow=createSettings(window,*this,true);
    menuOpen=false;
}
void App::skipSetup() {
    if (settings.setupComplete) return;
    auto value=settings;
    value.setupComplete=true;
    value.save(config);
    settings.setupComplete=true;
    settings.schema=Settings::currentSchema;
}

void App::runCommand(int id) {
    cancelChoice();
    switch (id) {
    case TrayOpen: show(false); return;
    case TrayCompact: show(true); return;
    case TrayFolder: openFolder(settings.folder); return;
    case TrayPause: togglePause(); return;
    case TrayExit: DestroyWindow(window); return;
    case TrayToggle: changeMode(!settings.automatic); return;
    case TrayUpdates: openSettings(); if(settingsWindow) PostMessageW(settingsWindow,WM_COMMAND,508,0); checkUpdates(); return;
    case Manual: changeMode(false); return;
    case Automatic: changeMode(true); return;
    case SettingsButton: openSettings(); return;
    case Refresh: refreshHistory(); return;
    case SystemSettings: openHistorySettings(window); return;
    case All: case Images: case Text: case Favorites: case Recent:
        closeHover();
        scroll.jump(0);
        category = id;
        InvalidateRect(window, nullptr, TRUE);
        for (int item = All; item <= Recent; ++item) InvalidateRect(GetDlgItem(window, item), nullptr, TRUE);
        rebuildList();
        return;
    }
    auto row = selection();
    if (!row) return;
    switch (id) {
    case Save: case SaveAs: case SaveOther: case SaveAsOther: {
        auto kind = preferred(row->item, settings);
        if (!kind) return;
        if (id == SaveOther || id == SaveAsOther) *kind = *kind == Kind::Image ? Kind::Text : Kind::Image;
        saveRow(*row, *kind, id == SaveAs || id == SaveAsOther);
        return;
    }
    case Reveal:
        if (auto it = saved.find(row->item.stamp.id); it != saved.end()) revealFile(it->second);
        return;
    case Copy: case CopyAndPaste: copyRow(*row,id==CopyAndPaste); return;
    case ViewItem: showPreview(row->item,false); return;
    case Favorite: starRow(*row); return;
    case Remove: deleteRow(*row); return;
    }
}
void App::highlightRow(int index, int action) {
    if (hoverRow == index && hoverAction == action) return;
    for (int item : {hoverRow, index}) if (item >= 0) {
        RECT rect{};
        if (SendMessageW(list, LB_GETITEMRECT, item, reinterpret_cast<LPARAM>(&rect)) != LB_ERR)
            InvalidateRect(list, &rect, FALSE);
    }
    hoverRow = index;
    hoverAction = action;
}
LRESULT CALLBACK App::searchProc(HWND edit, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    auto result = DefSubclassProc(edit,msg,w,l);
    if (msg == WM_NCDESTROY) { RemoveWindowSubclass(edit,searchProc,id); return result; }
    if ((msg != WM_PAINT && msg != WM_PRINTCLIENT) || GetWindowTextLengthW(edit)) return result;
    auto& app = *reinterpret_cast<App*>(data);
    HDC dc = msg == WM_PAINT ? GetDC(edit) : reinterpret_cast<HDC>(w);
    if (!dc) return result;
    const bool focused = GetFocus() == edit && msg == WM_PAINT;
    if (focused) HideCaret(edit);
    RECT bounds{};
    GetClientRect(edit,&bounds);
    fill(dc,bounds,app.palette.paper);
    auto previous = SelectObject(dc,app.font);
    bounds.left += MulDiv(1,app.dpi,96);
    putText(dc,tr(S::Search),bounds,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,app.palette.muted);
    SelectObject(dc,previous);
    if (focused) ShowCaret(edit);
    if (msg == WM_PAINT) ReleaseDC(edit,dc);
    return result;
}
LRESULT CALLBACK App::listProc(HWND control, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto& app = *reinterpret_cast<App*>(data);
    if (msg==WM_ERASEBKGND) return 1;
    if (msg==WM_WINDOWPOSCHANGING) {
        auto position=reinterpret_cast<WINDOWPOS*>(l);
        if (!(position->flags&SWP_NOSIZE)) position->flags|=SWP_NOCOPYBITS;
    }
    if (msg==WM_SIZE) InvalidateRect(control,nullptr,FALSE);
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint{};
        auto dc=BeginPaint(control,&paint);
        app.paintHistory(dc,true);
        EndPaint(control,&paint);
        return 0;
    }
    if (msg==WM_PRINTCLIENT) { app.paintHistory(reinterpret_cast<HDC>(w),false); return 0; }
    if (msg==LB_GETTOPINDEX) return app.scroll.position/app.rowHeight();
    if (msg==LB_GETITEMRECT) {
        if (w>=app.visible.size() || !l) return LB_ERR;
        *reinterpret_cast<RECT*>(l)=app.historyRect(w);
        return 0;
    }
    if (msg==LB_ITEMFROMPOINT) {
        RECT bounds{};
        GetClientRect(control,&bounds);
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        const auto index=std::max(0,(static_cast<int>(p.y)+app.scroll.position)/app.rowHeight());
        return MAKELRESULT(index,!PtInRect(&bounds,p)||static_cast<size_t>(index)>=app.visible.size());
    }
    if (msg==WM_MOUSEWHEEL) {
        app.cancelChoice();
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if (app.viewer && app.viewer->hasPoint(p)) SendMessageW(app.viewer->handle(),msg,w,l);
        else app.scrollInput(-1,GET_WHEEL_DELTA_WPARAM(w));
        return 0;
    }
    if (msg==WM_MOUSEMOVE || msg==WM_LBUTTONUP || msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK) {
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        const auto hit=SendMessageW(control,LB_ITEMFROMPOINT,0,l);
        int idx=HIWORD(hit)?-1:LOWORD(hit);
        int action=0;
        if (idx>=0) {
            RECT card=cardBounds(app.historyRect(static_cast<size_t>(idx)),app.dpi);
            if (!PtInRect(&card,p)) idx=-1;
            else for (int a:{1,2}) {
                const auto r=cardAction(card,app.dpi,a,app.compact);
                if (PtInRect(&r,p)) action=a;
            }
        }
        if (msg==WM_MOUSEMOVE) {
#ifndef CS_UI_FIXTURE
            TRACKMOUSEEVENT mouse{sizeof mouse,TME_LEAVE,control,0};
            if (app.hoverRow<0 && idx>=0) TrackMouseEvent(&mouse);
#endif
            app.highlightRow(idx,action);
            app.considerHover(action?-1:idx,p);
        } else if (msg==WM_LBUTTONDOWN) {
#ifndef CS_UI_FIXTURE
            SetFocus(control);
#endif
            if (idx>=0 && !action) SendMessageW(control,LB_SETCURSEL,idx,0);
            InvalidateRect(control,nullptr,FALSE);
        } else if (msg==WM_LBUTTONDBLCLK && idx>=0 && !action && app.settings.previews) {
            auto& item=app.rows[app.visible[idx]].item;
            const auto card=cardBounds(app.historyRect(static_cast<size_t>(idx)),app.dpi);
            const auto thumb=cardThumbnail(card,app.dpi,app.compact,item.image);
            if (!item.image || PtInRect(&thumb,p)) {
                app.cancelChoice();
                app.ignoreMouseUp=true;
                app.showPreview(item,false);
            }
        } else if (msg==WM_LBUTTONUP) {
            if (!std::exchange(app.ignoreMouseUp,false) && idx>=0) {
                if (action==2) {
                    ClientToScreen(control,&p);
                    app.listContext(p);
                } else SendMessageW(app.window,listClick,idx,action);
            }
        }
        return 0;
    }
    if (msg==WM_MOUSELEAVE) { app.highlightRow(-1,0); app.leavePreview(); }
    const auto result=DefSubclassProc(control,msg,w,l);
    if (msg==WM_KEYDOWN) {
        app.revealSelection();
        SetTimer(app.window,viewTimer,55,nullptr);
    }
    if (msg==LB_SETCURSEL || msg==WM_SETFOCUS || msg==WM_KILLFOCUS) InvalidateRect(control,nullptr,FALSE);
    return result;
}
LRESULT CALLBACK App::windowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, w, l);
    try { return app->dispatch(message, w, l); }
    catch (...) {
        auto error = errorText();
        journalEvent(LogLevel::Error, "UI", "Window message failed");
        if (message == WM_CREATE) {
            MessageBoxW(window, error.c_str(), L"Clipboard Saver", MB_OK | MB_ICONERROR);
            return -1;
        }
        if (IsWindowVisible(window)) app->setStatus(error);
        else app->updateTray(false, error.c_str(), true);
        return 0;
    }
}
LRESULT App::dispatch(UINT message, WPARAM w, LPARAM l) {
#ifdef CS_UI_FIXTURE
    if (message==WM_APP+125 && w<=static_cast<unsigned>(HistoryState::Disabled)) {
        fixtureHistoryState=static_cast<HistoryState>(w);
        refreshHistory();
        return 1;
    }
    if (message==WM_APP+119) return loadFixtureUpdate(w!=0);
    if (message==WM_APP+118 && w<5) {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return (compactPhases[w+1].QuadPart-compactPhases[w].QuadPart)*1000000/frequency.QuadPart;
    }
    if (message==WM_APP+113) {
        ValidateRect(window,nullptr);
        ValidateRect(list,nullptr);
        if (!SetWindowPos(window,nullptr,0,0,LOWORD(l),HIWORD(l),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE)) return 0;
        RECT dirty{},client{};
        GetClientRect(list,&client);
        return GetUpdateRect(list,&dirty,FALSE) && EqualRect(&client,&dirty);
    }
    if (message==WM_APP+114) {
        if (w==0) return fixturePastes;
        if (w==1) return fixtureCopies;
        if (w==2) return fixtureMenus;
        if (w==3) return pendingClick.empty()?0:1;
        if (w==4) return static_cast<LRESULT>(favorites.size());
        if (w==5) {
            Stamp stamp;
            GetLocalTime(&stamp.time);
            worker->saveAuto(settings,std::move(stamp),Payload{Kind::Text,L"Automatic synthetic export",{},false});
            return 0;
        }
        if (w==6) {
            const auto event=L"Local\\ClipboardSaver.UiFixture.Save."+std::to_wstring(GetCurrentProcessId());
            auto gate=std::make_shared<Handle>(OpenEventW(SYNCHRONIZE,FALSE,event.c_str()));
            return *gate && worker->enqueue(Worker::User,[gate](FileSaver&,const Worker::Sink&) {
                WaitForSingleObject(gate->value,30000);
            });
        }
    }
    if (message==WM_APP+115) {
        const auto original=settings;
        auto trial=original;
        trial.replaceWinV=false;
        const UINT mods=MOD_CONTROL|MOD_ALT|MOD_SHIFT;
        trial.keys[OpenKey]={mods,VK_F13};
        trial.keys[QuickKey]={mods,VK_F14};
        trial.keys[PauseKey]={};
        trial.keys[SaveKey]={};
        std::wstring error;
        fixtureHotkeys=true;
        unsigned checks=applied(trial,error) ? 1 : 0;
        auto duplicate=trial;
        duplicate.keys[SaveKey]=trial.keys[QuickKey];
        if (!applied(duplicate,error) && error==tr(S::HotkeyDuplicate)) checks|=2;
        const bool occupied=RegisterHotKey(list,222,mods|MOD_NOREPEAT,VK_F15)!=FALSE;
        auto conflict=trial;
        conflict.keys[OpenKey]={mods,VK_F16};
        conflict.keys[QuickKey]={mods,VK_F15};
        if (occupied && !applied(conflict,error) && error.starts_with(tr(S::HotkeyBusy))) checks|=4;
        if (hotkeys[OpenKey] && hotkeys[QuickKey] && settings.keys[OpenKey]==trial.keys[OpenKey] &&
            settings.keys[QuickKey]==trial.keys[QuickKey]) checks|=8;
        if (occupied) UnregisterHotKey(list,222);
        for (int i:{OpenKey,QuickKey,PauseKey}) {
            if (hotkeys[i]) UnregisterHotKey(window,10+i);
            hotkeys[i]=false;
        }
        fixtureHotkeys=false;
        return applied(original,error) ? checks : 0;
    }
    if (message == WM_APP+104) {
        if (w<rows.size()) showPreview(rows[w].item,l!=0);
        return 0;
    }
    if (message == WM_APP+105) return scroll.position;
    if (message == WM_APP+106) return scroll.running;
    if (message == WM_APP+107) return viewer ? reinterpret_cast<LRESULT>(viewer->handle()) : 0;
    if (message == WM_APP+111 && viewer) return SendMessageW(viewer->handle(),static_cast<UINT>(w),0,l);
    if (message == WM_APP+112) {
        HWND target=l && viewer?viewer->handle():list;
        return SendMessageW(target,WM_MOUSEWHEEL,w,0);
    }
    // Test-only DPI notification so layout can be exercised without changing Windows settings.
    if (message == WM_APP+110) return SendMessageW(list,static_cast<UINT>(w),0,l);
    if (message == WM_APP+109) return (hoverArmed ? 1000 : 0) + (hoverRow+1)*10;
    if (message == WM_APP+108) return viewer ? viewer->fixtureReady() : 0;
    if (message == WM_APP+103) {
        const UINT requested = LOWORD(w);
        HWND target = HIWORD(w) && settingsWindow ? settingsWindow : window;
        RECT r{};
        GetWindowRect(target,&r);
        r.left = -30000; r.top = -30000;
        r.right = r.left + LOWORD(l); r.bottom = r.top + HIWORD(l);
        return SendMessageW(target,WM_DPICHANGED,MAKEWPARAM(requested,requested),reinterpret_cast<LPARAM>(&r));
    }
#endif
    if (taskbarCreated && message == taskbarCreated) {
        trayAdded = updateTray(true);
        return 0;
    }
    switch (message) {
    case WM_CREATE: initialize(); return 0;
    case WM_WINDOWPOSCHANGING: {
        auto position=reinterpret_cast<WINDOWPOS*>(l);
        if (!(position->flags&SWP_NOSIZE)) position->flags|=SWP_NOCOPYBITS;
        break;
    }
    case WM_ENTERSIZEMOVE:
        resizing=true;
        GetWindowRect(window,&resizeStart);
        cancelChoice();
        closeHover();
        return 0;
    case WM_EXITSIZEMOVE:
        if (std::exchange(resizing,false)) {
            rememberWindow();
            if (IsWindowVisible(window)) SetTimer(window,viewTimer,70,nullptr);
        }
        return 0;
    case WM_NCHITTEST:
        if (compact) {
            const auto hit=DefWindowProcW(window,message,w,l);
            if (hit==HTCLIENT) {
                POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
                ScreenToClient(window,&point);
                if (point.y>=0 && point.y<MulDiv(10,dpi,96)) return HTCAPTION;
            }
            return hit;
        }
        break;
    case WM_SIZE:
        if (list && w!=SIZE_MINIMIZED && !preparingWindow) { closeHover(); layout(); }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: paintChrome(reinterpret_cast<HDC>(w)); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(window,&ps);
        HDC paint=dc;
        auto buffer=IsRectEmpty(&ps.rcPaint)?nullptr:BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&paint);
        paintChrome(buffer?paint:dc);
        if (buffer) EndBufferedPaint(buffer,TRUE);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto mm = reinterpret_cast<MINMAXINFO*>(l);
        MONITORINFO monitor{sizeof monitor};
        const bool known = GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE;
        mm->ptMinTrackSize = {std::min<LONG>(MulDiv(compact ? 410 : 600, dpi, 96),
                known ? monitor.rcWork.right-monitor.rcWork.left : LONG_MAX),
            std::min<LONG>(MulDiv(compact ? 295 : 400, dpi, 96),
                known ? monitor.rcWork.bottom-monitor.rcWork.top : LONG_MAX)};
        return 0;
    }
    case WM_DPICHANGED: {
        const bool alreadyPreparing=std::exchange(preparingWindow,true);
        dpi = HIWORD(w);
        const auto& bounds = *reinterpret_cast<RECT*>(l);
        SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                     bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
        updateTheme();
        preparingWindow=alreadyPreparing;
        if (!preparingWindow) layout();
        return 0;
    }
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: if (list) updateTheme(); return 0;
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: {
        auto dc = reinterpret_cast<HDC>(w);
        if (message == WM_CTLCOLORLISTBOX) {
            SetBkColor(dc,palette.back);
            return reinterpret_cast<LRESULT>(backBrush);
        }
        SetTextColor(dc, palette.ink);
        SetBkColor(dc, palette.paper);
        if (reinterpret_cast<HWND>(l) == status) {
            SetBkColor(dc, palette.sidebar);
            SetDCBrushColor(dc, palette.sidebar);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        return reinterpret_cast<LRESULT>(pane);
    }
    case WM_DRAWITEM:
        if (w!=List) draw(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
        return TRUE;
    case styledScroll:
        if (reinterpret_cast<HWND>(l)==scrollbar) scrollInput(SB_THUMBTRACK,static_cast<int>(w));
        return 0;
    case WM_MOUSEWHEEL: scrollInput(-1,GET_WHEEL_DELTA_WPARAM(w)); return 0;
    case WM_NOTIFY:
        if (l && reinterpret_cast<NMHDR*>(l)->hwndFrom==tips && reinterpret_cast<NMHDR*>(l)->code==TTN_GETDISPINFOW) {
            auto info=reinterpret_cast<NMTTDISPINFOW*>(l);
            const auto child=reinterpret_cast<HWND>(info->hdr.idFrom);
            info->lpszText=const_cast<wchar_t*>(child==list?
                hoverAction==1?tr(S::Favorite):hoverAction==2?tr(S::CardMenuHint):L"":tr(S::Refresh));
            return 0;
        }
        break;
    case WM_VSCROLL:
        if (reinterpret_cast<HWND>(l)==scrollbar) {
            SCROLLINFO native{sizeof native,SIF_TRACKPOS};
            GetScrollInfo(scrollbar,SB_CTL,&native);
            scrollInput(LOWORD(w),native.nTrackPos);
        }
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == SearchBox && (HIWORD(w) == EN_SETFOCUS || HIWORD(w) == EN_KILLFOCUS))
            InvalidateRect(window,&searchFrame,FALSE);
        if (LOWORD(w) == SearchBox && HIWORD(w) == EN_CHANGE) {
            auto text = controlText(edit);
            if (query != text) {
                cancelChoice();
                query = std::move(text);
                closeHover();
                scroll.jump(0);
                cancelView();
                for (auto& row : rows) row.searched = row.matched = false;
                setStatus({});
                rebuildList();
                searchItems();
            }
        } else if (LOWORD(w) == List && HIWORD(w) == LBN_SELCHANGE) {
            SetTimer(window, viewTimer, 70, nullptr);
        } else if (HIWORD(w) == BN_CLICKED && LOWORD(w) != List) runCommand(LOWORD(w));
        return 0;
    case listClick: {
        if (w >= visible.size()) return 0;
        cancelChoice();
        if (l == 1) { starRow(rows[visible[w]]); }
        else {
            SendMessageW(list,LB_SETCURSEL,w,0);
            if (choiceAction()==ChooseOnly) return 0;
            if (auto row=selection()) {
                if (settings.previews && !row->item.current()) {
                    pendingClick=row->item.stamp.id;
                    SetTimer(window,copyTimer,GetDoubleClickTime(),nullptr);
                } else copyRow(*row,choiceAction()==PasteItem);
            }
        }
        return 0;
    }
    case WM_CONTEXTMENU:
        cancelChoice();
        if (reinterpret_cast<HWND>(w) == list) listContext({GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        return 0;
    case workReady: processResults(); return 0;
    case historyReady: finishHistory(); return 0;
    case historyStateChanged: refreshHistory(); return 0;
    case historyOpen:
        KillTimer(window,historyTimer);
        refreshHistory();
        return 0;
    case stopForInstall: DestroyWindow(window); return 0;
    case prepareUpdateStop:
        try {
            if (!settingsReadable) throw Error(tr(S::UpdateSettingsSaveFailed));
            settings.save(config);
            journalEvent(LogLevel::Info,"Updates","Settings saved before installer requested shutdown");
            return PostMessageW(window,stopForInstall,0,0)?1:2;
        } catch (...) {
            journalEvent(LogLevel::Error,"Updates","Update stopped because settings could not be saved");
            setStatus(tr(S::UpdateSettingsSaveFailed));
            return 2;
        }
    case updateRestartReady: return updateRestart==UpdateRestart::Succeeded?1:0;
    case previewLeave: leavePreview(); return 0;
    case trayGone: if (tray==reinterpret_cast<HWND>(w)) tray=nullptr; return 0;
    case updateReady: onUpdateReady(); return 0;
    case historyChanged:
        historyDirty = true;
        if (IsWindowVisible(window) && GetForegroundWindow() == window) SetTimer(window, historyTimer, 160, nullptr);
        return 0;
    case WM_CLIPBOARDUPDATE: clipboardEvent(clipboardMoment()); return 0;
    case WM_TIMER:
        KillTimer(window, w);
        if (w == updateInstallerTimer) pollUpdateInstaller();
        if (w == historyTimer) refreshHistory();
        if (w == viewTimer) requestPreviews();
        if (w == scrollTimer) scrollFrame();
        if (w == pasteTimer) finishPaste();
        if (w==compactNoticeTimer && compact) { SetWindowTextW(status,L""); ShowWindow(status,SW_HIDE); }
        if (w == hoverTimer && hoverArmed && hoverItem) {
            POINT p{};
            GetCursorPos(&p);
#ifdef CS_UI_FIXTURE
            p={hoverAnchor.left+2,hoverAnchor.top+2};
#endif
            if (PtInRect(&hoverAnchor,p)) showPreview(*hoverItem,true);
            else closeHover();
        }
        if (w == closeTimer && viewer && viewer->isHover()) {
            POINT p{};
            GetCursorPos(&p);
            if (!viewer->hasPoint(p) && !PtInRect(&hoverAnchor,p)) closeHover();
        }
        if (w == copyTimer && !pendingClick.empty()) {
            auto id=std::exchange(pendingClick,{});
            auto row=std::ranges::find_if(visible,[&](size_t i){return rows[i].item.stamp.id==id;});
            if (row!=visible.end() && choiceAction()!=ChooseOnly && GetForegroundWindow()==window)
                copyRow(rows[*row],choiceAction()==PasteItem);
        }
        if (w == historyTimeout && history) {
            auto operation = std::exchange(history, nullptr);
            listing = false;
            try { operation.Cancel(); } catch (...) {}
            if (IsWindowVisible(window)) {
                journalEvent(LogLevel::Warn, "History", "History request timed out", ERROR_TIMEOUT);
                setSource(S::HistoryTimeout);
                liveFallback();
            }
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w)==WA_INACTIVE && !menuOpen && !popupForeground(reinterpret_cast<HWND>(l))) {
            cancelChoice();
            pasteTarget={};
        }
        if (LOWORD(w)!=WA_INACTIVE && !compact && l) {
            auto previous=reinterpret_cast<HWND>(l);
            if (previous!=window && previous!=settingsWindow && !popupForeground(previous))
                pasteTarget=PasteTarget::capture(previous);
        }
        if (LOWORD(w) == WA_INACTIVE && compact && settings.dismissOnBlur && !menuOpen && !settingsWindow && !popupForeground(reinterpret_cast<HWND>(l)))
            hide();
        else if (LOWORD(w)!=WA_INACTIVE && IsWindowVisible(window)) {
            if (checkHistoryState() && historyState!=HistoryState::Enabled) refreshHistory();
            else if (historyDirty) SetTimer(window, historyTimer, 80, nullptr);
        }
        return 0;
    case WM_HOTKEY:
        if (recordingShortcut || (settingsWindow && GetForegroundWindow()==settingsWindow)) return 0;
        if (w == 10 + OpenKey) { if (!settings.setupComplete) openSetup(); else show(true); }
        if (w==10+QuickKey) saveCurrent(GetClipboardSequenceNumber());
        if (w == 10 + PauseKey) togglePause();
        return 0;
    case compactAction:
        if (w) journalEvent(LogLevel::Warn,"Hotkey","Windows did not accept the Win+V neutral key pair");
        else if (!recordingShortcut) show(true);
        return 0;
    case openExisting: if (!settings.setupComplete) openSetup(); else show(false); return 0;
    case setupAction: openSetup(); return 0;
    case settingsGone:
        settingsWindow = nullptr;
        if (compact && settings.dismissOnBlur && GetForegroundWindow() != window && !popupForeground(GetForegroundWindow())) hide();
        return 0;
    case trayMessage:
        if (LOWORD(l) == NIN_SELECT || LOWORD(l) == NIN_KEYSELECT || LOWORD(l) == WM_LBUTTONUP)
            PostMessageW(window,openExisting,0,0);
        if (LOWORD(l) == WM_CONTEXTMENU || LOWORD(l) == WM_RBUTTONUP) trayContext();
        return 0;
    case WM_CLOSE:
        if (compact || (settings.closeTray && trayAdded)) hide();
        else DestroyWindow(window);
        return 0;
    case WM_DESTROY: teardown(); PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(window,message,w,l);
}
int App::run(bool startup,UpdateRestart restart) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = windowProc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = mainClass;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&cls);
    auto screenDpi = GetDpiForSystem();
    DWORD ex=WS_EX_CONTROLPARENT;
#ifdef CS_UI_FIXTURE
    if (fixtureDwm()) ex|=WS_EX_NOACTIVATE;
#endif
    BufferedPaintInit();
    HWND created = CreateWindowExW(ex, mainClass, tr(S::AppTitle), WS_OVERLAPPEDWINDOW |
        WS_CLIPCHILDREN | WS_CLIPSIBLINGS, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(706, screenDpi, 96),
        MulDiv(687, screenDpi, 96), nullptr, nullptr, cls.hInstance, this);
    if (!created) { BufferedPaintUnInit(); return 1; }
    if (restart!=UpdateRestart::None) {
        updateRestart=restart;
        if (!settings.setupComplete) {
            settings.setupComplete=true;
            try { if (settingsReadable) settings.save(config); }
            catch (...) { journalEvent(LogLevel::Error,"Updates","Could not persist the setup completion marker"); }
        }
        journalEvent(LogLevel::Info,"Updates",restart==UpdateRestart::Succeeded?
            "Updated executable version confirmed after restart":"Previous executable restarted after incomplete update");
    }
    SetWindowPos(window,nullptr,0,0,MulDiv(settings.mainWidth,dpi,96),MulDiv(settings.mainHeight,dpi,96),
                 SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOCOPYBITS);
    if (!settings.setupComplete && !startup) openSetup();
    else if (!(trayAdded && (settings.startTray || !settings.setupComplete))) show(false);
    if (startup && background()) setStatus({});
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (tray && msg.hwnd==tray && msg.message==WM_KEYDOWN) {
            DispatchMessageW(&msg);
            continue;
        }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && viewer &&
            (msg.hwnd==window || IsChild(window,msg.hwnd) || viewer->contains(msg.hwnd))) {
            closePreview();
            continue;
        }
        if (viewer && viewer->contains(msg.hwnd) && IsDialogMessageW(viewer->handle(),&msg)) continue;
        if (settingsWindow && settingsInput(settingsWindow,msg)) continue;
        if (settingsWindow && msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE &&
            (msg.hwnd == settingsWindow || IsChild(settingsWindow, msg.hwnd)) &&
            !SendMessageW(msg.hwnd, CB_GETDROPPEDSTATE, 0, 0)) {
            DestroyWindow(settingsWindow);
            continue;
        }
        if (settingsWindow && msg.message == WM_KEYDOWN && (msg.wParam == VK_PRIOR || msg.wParam == VK_NEXT) &&
            (msg.hwnd == settingsWindow || (IsChild(settingsWindow,msg.hwnd) &&
             GetDlgCtrlID(msg.hwnd) >= 500 && GetDlgCtrlID(msg.hwnd) <= 509))) {
            SendMessageW(settingsWindow,WM_VSCROLL,msg.wParam == VK_PRIOR ? SB_PAGEUP : SB_PAGEDOWN,0);
            continue;
        }
        if (settingsWindow && IsDialogMessageW(settingsWindow, &msg)) continue;
        if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) &&
            (msg.hwnd == window || IsChild(window, msg.hwnd))) {
            Key key{heldModifiers(), static_cast<UINT>(msg.wParam)};
            if (key == settings.keys[SaveKey] && !(msg.lParam & (1LL << 30))) { runCommand(Save); continue; }
            if (msg.wParam == VK_ESCAPE && compact) { cancelPaste(); hide(); continue; }
            if (msg.wParam == VK_RETURN && msg.hwnd == list) { runCommand(choiceAction()==PasteItem?CopyAndPaste:Copy); continue; }
            if (msg.wParam == 'F' && key.mods == MOD_CONTROL) { SetFocus(edit); continue; }
            if (msg.wParam == VK_F5 && !key.mods) { refreshHistory(); continue; }
        }
        if (IsDialogMessageW(window, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    BufferedPaintUnInit();
    rows.clear();
    return static_cast<int>(msg.wParam);
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    try {
        const auto name = cs::mutexName();
        cs::Handle instance(CreateMutexW(nullptr, FALSE, name.c_str()));
        auto status = GetLastError();
        if (!instance) cs::fail(cs::tr(cs::S::CreateInstance), status);
        int count{};
        auto args=std::unique_ptr<LPWSTR,decltype(&LocalFree)>(CommandLineToArgvW(GetCommandLineW(),&count),LocalFree);
        const auto arguments=args.get();
        const std::wstring_view command=count>1?arguments[1]:L"";
        const bool startup=command==L"--startup" && count==2;
        const bool shutdown=command==L"--shutdown" && (count==2 || count==3);
        if (command==L"--clean-temporary" && count==2) {
            if (status==ERROR_ALREADY_EXISTS) return 2;
            const auto directory=cs::fs::path(cs::modulePath()).parent_path();
            if (!cs::fs::is_regular_file(directory/L"installed.flag")) return 2;
#ifdef CS_UI_FIXTURE
            const auto profile=directory/L"QaConfig"/L"ClipboardSaver.ini";
#else
            const auto profile=cs::settingsPath();
#endif
            cs::cleanTemporaryFiles(cs::Settings::load(profile),profile,false);
            return 0;
        }
        cs::UpdateRestart restart=cs::UpdateRestart::None;
        if (command==L"--updated" || command==L"--update-recovered") {
            if (count!=3 || arguments[2]!=std::wstring_view(cs::version) ||
                !cs::fs::is_regular_file(cs::fs::path(cs::modulePath()).parent_path()/L"installed.flag")) return 2;
            restart=command==L"--updated"?cs::UpdateRestart::Succeeded:cs::UpdateRestart::Recovered;
        }
        if (status == ERROR_ALREADY_EXISTS) {
            if (restart!=cs::UpdateRestart::None) return 2;
            if (!startup) {
                HWND window{};
                for (unsigned attempt = 0; !window && attempt < 50; ++attempt) {
                    window = FindWindowW(cs::mainClass, nullptr);
                    if (!window) Sleep(40);
                }
                if (window) {
                    DWORD pid{};
                    GetWindowThreadProcessId(window, &pid);
                    if (shutdown) {
                        cs::Handle running(OpenProcess(SYNCHRONIZE|(count==3?PROCESS_QUERY_LIMITED_INFORMATION:0),FALSE,pid));
                        if (!running || (count==3 && !cs::processMatches(running.value,arguments[2]))) return 2;
                        DWORD_PTR reply{};
                        if (!SendMessageTimeoutW(window,cs::prepareUpdateStop,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,5000,&reply) ||
                            reply==2 || (!reply && !PostMessageW(window,cs::stopForInstall,0,0))) return 2;
                        return WaitForSingleObject(running.value,60000)==WAIT_OBJECT_0 ? 0 : 2;
                    }
                    AllowSetForegroundWindow(pid);
                    PostMessageW(window, cs::openExisting, 0, 0);
                }
            }
            return shutdown?2:0;
        }
        if (shutdown) return 0;
        args.reset();
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        INITCOMMONCONTROLSEX common{sizeof common, ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES};
        InitCommonControlsEx(&common);
        int result{};
        {
            cs::App app;
            result = app.run(startup,restart);
        }
        winrt::uninit_apartment();
        return result;
    } catch (...) {
        auto message = cs::errorText();
        MessageBoxW(nullptr, message.c_str(), L"Clipboard Saver", MB_OK | MB_ICONERROR);
        return 1;
    }
}
