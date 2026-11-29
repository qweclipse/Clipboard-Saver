#include "app.h"

namespace cs {
namespace {
App* pasteWatcher{};
DWORD identify(HWND hwnd, DWORD& process) {
    return hwnd && IsWindow(hwnd)?GetWindowThreadProcessId(hwnd,&process):0;
}
bool modifiersReleased() {
    constexpr int keys[]{VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN,'V',VK_RETURN,VK_LBUTTON,VK_RBUTTON};
    for (int key : keys)
        if (GetAsyncKeyState(key)&0x8000) return false;
    return true;
}
bool typingFocus(const PasteTarget& target) {
    GUITHREADINFO input{sizeof input};
    constexpr DWORD modal=GUI_INMOVESIZE|GUI_INMENUMODE|GUI_SYSTEMMENUMODE|GUI_POPUPMENUMODE;
    return GetGUIThreadInfo(target.thread,&input) && !(input.flags&modal) && input.hwndActive==target.window &&
        input.hwndFocus==target.focus;
}
}

bool PasteTarget::valid() const {
    DWORD actual{};
    return thread && focus && identify(window,actual)==thread && actual==process &&
        identify(focus,actual)==thread && actual==process && GetAncestor(focus,GA_ROOT)==window &&
        IsWindowVisible(window) && IsWindowEnabled(focus) && IsWindowEnabled(window) && !IsIconic(window);
}
PasteTarget PasteTarget::capture(HWND hwnd) {
    PasteTarget result{};
    if (!hwnd || hwnd==GetShellWindow()) return {};
    wchar_t cls[64]{};
    GetClassNameW(hwnd,cls,static_cast<int>(std::size(cls)));
    if (lstrcmpW(cls,L"Shell_TrayWnd")==0 || lstrcmpW(cls,L"Shell_SecondaryTrayWnd")==0 ||
        lstrcmpW(cls,L"NotifyIconOverflowWindow")==0) return {};
    result.window=hwnd;
    result.thread=identify(hwnd,result.process);
    GUITHREADINFO input{sizeof input};
    if (!result.thread || result.process==GetCurrentProcessId() ||
        !GetGUIThreadInfo(result.thread,&input)) return {};
    result.focus=input.hwndFocus;
    return result.valid()?result:PasteTarget{};
}

void App::cancelChoice() {
    pendingClick.clear();
    KillTimer(window,copyTimer);
}
void App::cancelPaste(const char* reason) {
    KillTimer(window,pasteTimer);
    if (pasteWatch) {
        UnhookWinEvent(pasteWatch);
        pasteWatch=nullptr;
        pasteWatcher=nullptr;
    }
    pasteJob={};
    if (reason) {
        journalEvent(LogLevel::Info,"Paste",reason);
        setStatus(tr(S::PasteManual));
        if (!IsWindowVisible(window) && settings.notice) updateTray(false,tr(S::PasteManual));
    }
}
void CALLBACK App::watchPaste(HWINEVENTHOOK hook,DWORD,HWND active,LONG,LONG,DWORD,DWORD) {
    auto self=pasteWatcher;
    if (self && self->pasteWatch==hook && active!=self->pasteJob.target.window)
        self->cancelPaste("Paste cancelled after a foreground change");
}
void App::queuePaste(PasteTarget target,DWORD sequence) {
    journalEvent(LogLevel::Debug,"Paste","Paste requested");
    if (!target.valid() || !sequence || GetClipboardSequenceNumber()!=sequence ||
        GetForegroundWindow()!=window) {
        if (compact) hide();
        cancelPaste("Paste target or clipboard is no longer current");
        return;
    }
    // Transfer foreground while this window still owns it. Hide in the same UI turn.
    const bool previousMenu=std::exchange(menuOpen,true);
    SetForegroundWindow(target.window);
    hide();
    menuOpen=previousMenu;
    if (GetForegroundWindow()!=target.window) {
        cancelPaste("Could not restore the original foreground window");
        return;
    }
    pasteJob={target,sequence,GetTickCount64()+1000};
    pasteWatcher=this;
    pasteWatch=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,watchPaste,0,0,WINEVENT_OUTOFCONTEXT);
    if (!pasteWatch) {
        pasteWatcher=nullptr;
        cancelPaste("Could not monitor the pending foreground transfer");
        return;
    }
    finishPaste();
}
void App::finishPaste() {
    const auto& job=pasteJob;
    if (!job.target.window) return;
    if (!job.target.valid() || GetForegroundWindow()!=job.target.window ||
        GetClipboardSequenceNumber()!=job.sequence) {
        cancelPaste("Paste cancelled because the window or clipboard changed");
        return;
    }
    if (GetTickCount64()>=job.deadline) {
        cancelPaste("Paste timed out while waiting for input focus or key release");
        return;
    }
    GUITHREADINFO input{sizeof input};
    if (GetGUIThreadInfo(job.target.thread,&input) && input.hwndFocus && input.hwndFocus!=job.target.focus) {
        cancelPaste("Paste cancelled because the focused control changed");
        return;
    }
    if (!typingFocus(job.target) || !modifiersReleased()) {
        if (!SetTimer(window,pasteTimer,24,nullptr)) cancelPaste("Could not schedule pending paste");
        return;
    }
    // SendInput enforces UIPI. It never releases a real key held by the user.
    INPUT keys[4]{};
    for (auto& key : keys) key.type=INPUT_KEYBOARD;
    keys[0].ki.wVk=keys[3].ki.wVk=VK_CONTROL;
    keys[1].ki.wVk=keys[2].ki.wVk='V';
    keys[2].ki.dwFlags=keys[3].ki.dwFlags=KEYEVENTF_KEYUP;
    if (GetForegroundWindow()!=job.target.window || GetClipboardSequenceNumber()!=job.sequence) {
        cancelPaste("Paste target changed before input");
        return;
    }
    const UINT sent=SendInput(4,keys,sizeof(INPUT));
    if (sent!=4) {
        if (sent==2) SendInput(2,keys+2,sizeof(INPUT));
        else if (sent==1 || sent==3) SendInput(1,keys+3,sizeof(INPUT));
        cancelPaste("Windows rejected some or all of the paste input");
    } else {
        journalEvent(LogLevel::Debug,"Paste","Paste input accepted");
        cancelPaste();
    }
}
}
