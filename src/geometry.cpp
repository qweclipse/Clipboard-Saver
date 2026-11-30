#include "app.h"
#include <shellscalingapi.h>

namespace cs {
RECT fitWindow(RECT area, POINT position, int width, int height) {
    const LONG w=std::clamp<LONG>(width,1,std::max(1L,area.right-area.left));
    const LONG h=std::clamp<LONG>(height,1,std::max(1L,area.bottom-area.top));
    const LONG x=std::clamp(position.x,area.left,std::max(area.left,area.right-w));
    const LONG y=std::clamp(position.y,area.top,std::max(area.top,area.bottom-h));
    return {x,y,x+w,y+h};
}

void App::placeCompact(bool frameChanged) {
    POINT pointer{};
    GetCursorPos(&pointer);
    POINT anchor=pointer;
    bool below=true;
    HMONITOR monitor{};
    if (settings.compactPlacement==WindowLast && settings.compactPosition) {
        anchor={settings.compactX,settings.compactY};
        below=false;
    } else if (settings.compactPlacement==WindowCorner) {
        monitor=MonitorFromWindow(pasteTarget.window?pasteTarget.window:window,MONITOR_DEFAULTTONEAREST);
        below=false;
    } else if (settings.compactPlacement!=WindowMouse) {
        GUITHREADINFO input{sizeof input};
        if (pasteTarget.thread && GetGUIThreadInfo(pasteTarget.thread,&input) && input.hwndCaret &&
            GetAncestor(input.hwndCaret,GA_ROOT)==pasteTarget.window) {
            POINT caret{input.rcCaret.left,input.rcCaret.bottom};
            if (ClientToScreen(input.hwndCaret,&caret) && MonitorFromPoint(caret,MONITOR_DEFAULTTONULL))
                anchor=caret;
        }
    }
    if (!monitor) monitor=MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof info};
    if (!GetMonitorInfoW(monitor,&info)) {
        journalEvent(LogLevel::Warn,"Geometry","Monitor bounds unavailable");
        return;
    }
    UINT scale=96, vertical=96;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&scale,&vertical);
    const bool useSavedSize=settings.rememberCompactSize || settings.lockCompactSize;
    const int w=MulDiv(useSavedSize?settings.compactWidth:520,scale,96);
    const int h=MulDiv(useSavedSize?settings.compactHeight:462,scale,96);
    const int margin=MulDiv(14,scale,96);
    if (settings.compactPlacement==WindowCorner) anchor={info.rcWork.right-w-margin,info.rcWork.top+margin};
    if (below) {
        if (anchor.y+margin+h<=info.rcWork.bottom) anchor.y+=margin;
        else if (anchor.y-h-margin>=info.rcWork.top) anchor.y-=h+margin;
    }
    auto r=fitWindow(info.rcWork,anchor,w,h);
#ifdef CS_UI_FIXTURE
    if (!fixtureDwm()) OffsetRect(&r,-30000-r.left,-30000-r.top);
#endif
    RECT current{};
    GetWindowRect(window,&current);
    if (!frameChanged && EqualRect(&r,&current)) return;
    UINT flags=SWP_NOOWNERZORDER|SWP_NOACTIVATE|(frameChanged?SWP_FRAMECHANGED:SWP_NOZORDER);
#ifdef CS_UI_FIXTURE
    if (!fixtureDwm()) flags|=SWP_NOZORDER;
#endif
    SetWindowPos(window,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,flags);
    if (useSavedSize || settings.compactPlacement==WindowLast)
        journalEvent(LogLevel::Debug,"Geometry","Restored compact window geometry");
}

void App::rememberWindow() {
    if (IsIconic(window) || IsZoomed(window)) return;
    RECT r{};
    if (!GetWindowRect(window,&r)) return;
    const int w=MulDiv(r.right-r.left,96,dpi), h=MulDiv(r.bottom-r.top,96,dpi);
    if (w<200 || w>10000 || h<160 || h>10000) {
        journalEvent(LogLevel::Warn,"Geometry","Discarded invalid window dimensions");
        return;
    }
    auto next=settings;
    bool changed=false;
    if (compact) {
        if (settings.rememberCompactSize && !settings.lockCompactSize) {
            changed=w!=settings.compactWidth || h!=settings.compactHeight;
            next.compactWidth=w;
            next.compactHeight=h;
        }
        if (r.left!=resizeStart.left || r.top!=resizeStart.top) {
            changed=true;
            next.compactX=r.left;
            next.compactY=r.top;
            next.compactPosition=true;
        }
    } else {
        changed=w!=settings.mainWidth || h!=settings.mainHeight;
        next.mainWidth=w;
        next.mainHeight=h;
    }
    if (!changed) return;
    try {
        next.save(config);
        next.schema=Settings::currentSchema;
        settings=std::move(next);
        journalEvent(LogLevel::Debug,"Geometry","Saved window geometry");
    } catch (...) {
        journalEvent(LogLevel::Warn,"Geometry","Window geometry could not be saved");
    }
}
}
