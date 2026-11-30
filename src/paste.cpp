#include "app.h"

namespace cs {
namespace {
App* pasteWatcher{};
DWORD identify(HWND hwnd, DWORD& process) {
    return hwnd && IsWindow(hwnd)?GetWindowThreadProcessId(hwnd,&process):0;
}
bool modifiersReleased() {
    constexpr int keys[]{VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN,'V'};
    for (int key : keys)
        if (GetAsyncKeyState(key)&0x8000) return false;
    return true;
}
}

bool PasteTarget::valid() const {
    DWORD actual{};
    return thread && identify(window,actual)==thread && actual==process;
}
PasteTarget PasteTarget::capture(HWND hwnd) {
    PasteTarget result{};
    if (!hwnd || hwnd==GetShellWindow()) return {};
    result.window=hwnd;
    result.thread=identify(hwnd,result.process);
    return result.thread && result.process!=GetCurrentProcessId()?result:PasteTarget{};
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
#ifdef CS_UI_FIXTURE
    if (sequence==fixtureClipboardSequence) ++fixturePastes;
    return;
#endif
    journalEvent(LogLevel::Debug,"Paste","Paste requested");
    if (!target.valid() || GetForegroundWindow()!=window) {
        if (compact && GetForegroundWindow()==window) hide();
        cancelPaste("Paste cancelled because the original window is unavailable or focus moved");
        return;
    }
    if (!sequence || GetClipboardSequenceNumber()!=sequence) {
        if (compact) hide();
        cancelPaste("Paste cancelled because the selected clipboard state could not be verified");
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
    finishPaste();
}
void App::finishPaste() {
    const auto& job=pasteJob;
    if (!job.target.window) return;
    if (!job.target.valid() || GetForegroundWindow()!=job.target.window) {
        cancelPaste("Paste cancelled because the original window was closed or lost focus");
        return;
    }
    if (GetClipboardSequenceNumber()!=job.sequence) {
        cancelPaste("Paste cancelled because the clipboard changed after selection");
        return;
    }
    if (GetTickCount64()>=job.deadline) {
        cancelPaste("Paste timed out while waiting for shortcut keys to be released");
        return;
    }
    if (!modifiersReleased()) {
        if (!pasteWatch) {
            pasteWatch=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,watchPaste,
                0,0,WINEVENT_OUTOFCONTEXT);
            if (!pasteWatch) {
                cancelPaste("Could not monitor the pending foreground transfer");
                return;
            }
            pasteWatcher=this;
        }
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
