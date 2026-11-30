
#include "app.h"
#include <windowsx.h>
#include <shellscalingapi.h>
#include <uxtheme.h>

namespace cs {
namespace {
constexpr wchar_t trayClass[]=L"ClipboardSaver.TrayMenu";
struct Entry { int id; S label; Glyph icon; bool separator=false; };
struct Tray {
    HWND owner{};
    Palette palette{};
    HFONT font{}, bold{};
    UINT dpi=96;
    int selected=0, height{};
    std::vector<Entry> entries;
    ~Tray() { if (font) DeleteObject(font); if (bold) DeleteObject(bold); }
    int px(int logical) const { return MulDiv(logical,dpi,96); }
    RECT row(HWND window,size_t index) const {
        RECT box{};
        GetClientRect(window,&box);
        int y=px(49);
        for (size_t i=0;i<=index;++i) if (entries[i].separator) y+=px(8);
        y+=static_cast<int>(index)*px(33);
        return {px(7),y,box.right-px(7),y+px(33)};
    }
    void paint(HWND window,HDC dc) const {
        RECT client{};
        GetClientRect(window,&client);
        rounded(dc,client,px(12),palette.paper,palette.border);
        auto previous=SelectObject(dc,bold);
        drawIcon(dc,Glyph::Clipboard,px(14),px(14),px(17),palette.accent);
        putText(dc,tr(S::AppTitle),{px(42),0,client.right-px(66),px(46)},DT_SINGLELINE|DT_VCENTER,palette.ink);
        SelectObject(dc,font);
        putText(dc,std::wstring(L"v")+version,{client.right-px(66),0,client.right-px(13),px(46)},
            DT_SINGLELINE|DT_VCENTER|DT_RIGHT,palette.muted);
        fill(dc,{px(9),px(46),client.right-px(9),px(47)},palette.border);
        for (size_t i=0;i<entries.size();++i) {
            const auto rectangle=row(window,i);
            if (entries[i].separator)
                fill(dc,{rectangle.left+px(5),rectangle.top-px(4),rectangle.right-px(5),rectangle.top-px(4)+1},palette.border);
            const bool active=static_cast<int>(i)==selected;
            if (active) rounded(dc,rectangle,px(9),palette.selected,palette.selected);
            auto color=active?palette.accentText:palette.ink;
            drawIcon(dc,entries[i].icon,rectangle.left+px(9),rectangle.top+px(8),px(17),active?palette.accent:palette.muted);
            putText(dc,tr(entries[i].label),{rectangle.left+px(38),rectangle.top,rectangle.right-px(9),rectangle.bottom},
                DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,color);
        }
        SelectObject(dc,previous);
    }
};
LRESULT CALLBACK trayProc(HWND window,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_NCCREATE) {
        auto transfer=static_cast<std::unique_ptr<Tray>*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(transfer->release()));
    }
    auto tray=reinterpret_cast<Tray*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!tray) return DefWindowProcW(window,msg,w,l);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        HDC paint=dc;
        auto buffer=IsRectEmpty(&ps.rcPaint)?nullptr:BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&paint);
        tray->paint(window,buffer?paint:dc);
        if (buffer) EndBufferedPaint(buffer,TRUE);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: tray->paint(window,reinterpret_cast<HDC>(w)); return 0;
    case WM_KEYDOWN:
        if (w==VK_ESCAPE) { DestroyWindow(window); return 0; }
        if (w==VK_DOWN || w==VK_UP || w==VK_HOME || w==VK_END) {
            const int count=static_cast<int>(tray->entries.size());
            tray->selected=w==VK_HOME?0:w==VK_END?count-1:(std::max(0,tray->selected)+(w==VK_DOWN?1:-1)+count)%count;
            InvalidateRect(window,nullptr,FALSE);
            return 0;
        }
        if ((w==VK_RETURN || w==VK_SPACE) && tray->selected>=0) {
            const auto target=tray->owner;
            const auto id=tray->entries[tray->selected].id;
            DestroyWindow(window);
            PostMessageW(target,WM_COMMAND,id,0);
            return 0;
        }
        break;
    case WM_MOUSEMOVE: case WM_LBUTTONUP: {
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        int selected=-1;
        for (size_t i=0;i<tray->entries.size();++i) {
            auto row=tray->row(window,i);
            if (PtInRect(&row,pt)) { selected=static_cast<int>(i); break; }
        }
        if (msg==WM_LBUTTONUP && selected>=0) {
            const auto target=tray->owner;
            const auto id=tray->entries[selected].id;
            DestroyWindow(window);
            PostMessageW(target,WM_COMMAND,id,0);
        } else if (tray->selected!=selected) {
            tray->selected=selected;
            InvalidateRect(window,nullptr,FALSE);
        }
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(w)==WA_INACTIVE) { DestroyWindow(window); return 0; }
        break;
    case WM_CLOSE: DestroyWindow(window); return 0;
    case WM_NCDESTROY:
        SendMessageW(tray->owner,trayGone,reinterpret_cast<WPARAM>(window),0);
        SetWindowLongPtrW(window,GWLP_USERDATA,0);
        delete tray;
        return DefWindowProcW(window,msg,w,l);
    }
    return DefWindowProcW(window,msg,w,l);
}
}
void App::closeTrayMenu() {
    if (tray && IsWindow(tray)) DestroyWindow(tray);
    tray=nullptr;
}
void App::trayContext() {
    if (auto target=PasteTarget::capture(GetForegroundWindow());target.window) pasteTarget=target;
    closeHover();
    closeTrayMenu();
    auto data=std::make_unique<Tray>();
    data->owner=window;
    data->palette=palette;
    data->entries={{TrayOpen,S::Open,Glyph::Open},{TrayCompact,S::OpenCompact,Glyph::Clipboard},
        {TrayToggle,settings.automatic?S::TrayAuto:S::TrayManual,Glyph::Toggle,true}};
    if (settings.automatic) data->entries.push_back({TrayPause,paused?S::ResumeAuto:S::PauseAuto,Glyph::Pause});
    data->entries.insert(data->entries.end(),{{TrayFolder,S::OpenSaveFolder,Glyph::Folder},
        {SettingsButton,S::Settings,Glyph::Settings,true},{TrayUpdates,S::CheckUpdates,Glyph::Download},
        {TrayExit,S::Exit,Glyph::Exit,true}});
    RECT anchor{};
    NOTIFYICONIDENTIFIER identifier{sizeof identifier,window,1};
    if (FAILED(Shell_NotifyIconGetRect(&identifier,&anchor))) {
        POINT pointer{};
        GetCursorPos(&pointer);
        anchor={pointer.x,pointer.y,pointer.x+1,pointer.y+1};
    }
    const auto monitor=MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof info};
    GetMonitorInfoW(monitor,&info);
    UINT ydpi=96;
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&data->dpi,&ydpi);
    data->font=uiFont(data->dpi);
    data->bold=uiFont(data->dpi,true);
    LONG width=data->px(288);
    for (const auto& row : data->entries)
        width=std::max<LONG>(width,measureText(data->font,tr(row.label))+data->px(65));
    data->height=data->px(60+33*static_cast<int>(data->entries.size())+8*3);
    LONG height=data->height;
    const auto area=info.rcWork;
    width=std::min(width,area.right-area.left);
    height=std::min(height,area.bottom-area.top);
    LONG x=anchor.right-width, y=anchor.top-height-3;
    if (anchor.top<area.top) y=area.top+3;
    if (anchor.left<area.left) { x=area.left+3; y=anchor.top; }
    if (anchor.left>=area.right) { x=area.right-width-3; y=anchor.top; }
    x=std::clamp(x,area.left,area.right-width);
    y=std::clamp(y,area.top,area.bottom-height);
    WNDCLASSW cls{};
    cls.lpfnWndProc=trayProc;
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=trayClass;
    RegisterClassW(&cls);
    DWORD extension=WS_EX_TOOLWINDOW|WS_EX_TOPMOST;
#ifdef CS_UI_FIXTURE
    extension=WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE;
    x=-30000; y=-30000;
#endif
    tray=CreateWindowExW(extension,trayClass,tr(S::AppTitle),WS_POPUP,
        x,y,width,height,window,nullptr,cls.hInstance,&data);
    if (tray) {
        HRGN roundedRegion=CreateRoundRectRgn(0,0,width+1,height+1,13,13);
        if (roundedRegion && !SetWindowRgn(tray,roundedRegion,FALSE)) DeleteObject(roundedRegion);
#ifdef CS_UI_FIXTURE
        SetWindowPos(tray,HWND_TOP,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
#else
        ShowWindow(tray,SW_SHOWNORMAL);
        SetForegroundWindow(tray);
        SetFocus(tray);
#endif
        journalEvent(LogLevel::Debug,"TrayMenu","Opened themed menu");
    } else journalEvent(LogLevel::Warn,"TrayMenu","Menu could not be created",GetLastError());
}
}
