
#include "app.h"
#include <windowsx.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <cmath>

namespace cs {
namespace {
constexpr wchar_t viewerClass[]=L"ClipboardSaver.Viewer";
enum {Fit=1, Actual, ZoomIn, ZoomOut, Dismiss, TextArea, TextTrack};
}
Viewer::~Viewer() {
    if (window) DestroyWindow(window);
    if (font) DeleteObject(font);
    if (field) DeleteObject(field);
    if (imageBits) DeleteObject(imageBits);
}
RECT Viewer::dimensions() const { RECT r{}; if (window) GetClientRect(window,&r); return r; }
bool Viewer::hasPoint(POINT p) const {
    RECT r{};
    return window && GetWindowRect(window,&r) && PtInRect(&r,p);
}
bool Viewer::open(HWND owner,const RECT& anchor,bool hover,Kind kind,const Settings& settings,
                  std::function<void()> closeWindow,std::function<void()> pointerInside,
                  std::function<void()> pointerOutside,std::function<void()> quality) {
    floating=hover;
    isImage=kind==Kind::Image;
    theme=settings.theme;
    close=std::move(closeWindow);
    inside=std::move(pointerInside);
    outside=std::move(pointerOutside);
    requestQuality=std::move(quality);
    WNDCLASSW cls{};
    cls.lpfnWndProc=procedure;
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.lpszClassName=viewerClass;
    RegisterClassW(&cls);
    const auto monitor=MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof info};
    GetMonitorInfoW(monitor,&info);
    UINT yDpi=96;
    dpi=GetDpiForWindow(owner);
    GetDpiForMonitor(monitor,MDT_EFFECTIVE_DPI,&dpi,&yDpi);
    const LONG width=std::min<LONG>(info.rcWork.right-info.rcWork.left,MulDiv(hover?settings.previewSize:820,dpi,96));
    const LONG height=std::min<LONG>(info.rcWork.bottom-info.rcWork.top,
        MulDiv(hover?std::max(220u,settings.previewSize*3/4):680,dpi,96));
    LONG x=anchor.right+2;
    if (x+width>info.rcWork.right) x=anchor.left-width+2;
    if (x<info.rcWork.left) x=anchor.left;
    LONG y=anchor.top;
    if (x>=anchor.left && x<anchor.right) y=anchor.bottom+2+MulDiv(8,dpi,96);
    if (!hover) {
        x=info.rcWork.left+(info.rcWork.right-info.rcWork.left-width)/2;
        y=info.rcWork.top+(info.rcWork.bottom-info.rcWork.top-height)/2;
    }
    x=std::clamp(x,info.rcWork.left,info.rcWork.right-width);
    y=std::clamp(y,info.rcWork.top,info.rcWork.bottom-height);
#ifdef CS_UI_FIXTURE
    x=-30000; y=-30000;
#endif
    auto style=hover ? WS_POPUP|WS_BORDER : WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_MAXIMIZEBOX;
    HWND made=CreateWindowExW(WS_EX_TOOLWINDOW | (hover ? WS_EX_NOACTIVATE : 0) | WS_EX_CONTROLPARENT,
        viewerClass,tr(isImage?S::Image:S::Text),style|WS_CLIPCHILDREN,x,y,width,height,owner,nullptr,cls.hInstance,this);
    if (!made) return false;
#ifdef CS_UI_FIXTURE
    ShowWindow(window,SW_SHOWNOACTIVATE);
#else
    BOOL animations=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    if (!hover || !settings.previewFade || !animations || !AnimateWindow(window,115,AW_BLEND)) {
        if (hover) SetWindowPos(window,HWND_TOP,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
        else ShowWindow(window,SW_SHOWNORMAL);
    }
#endif
    return true;
}
int Viewer::toolbarHeight() const {
    const bool stack=isImage && dimensions().right<MulDiv(510,dpi,96);
    return MulDiv(stack?71:40,dpi,96);
}
void Viewer::updateFont() {
    if (font) DeleteObject(font);
    font=uiFont(dpi);
    if (auto dc=GetDC(window)) {
        auto old=SelectObject(dc,font);
        TEXTMETRICW metric{};
        if (GetTextMetricsW(dc,&metric)) lineHeight=std::max(1L,metric.tmHeight);
        SelectObject(dc,old);
        ReleaseDC(window,dc);
    }
    for (HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
}
void Viewer::layout() {
    if (!window) return;
    const auto r=dimensions();
    const int width=MulDiv(r.right,96,dpi),height=MulDiv(r.bottom,96,dpi);
    const int top=MulDiv(toolbarHeight(),96,dpi);
    ChildLayout batch(window);
    batch.place(GetDlgItem(window,Dismiss),width-39,6,31,29,dpi);
    if (isImage) {
        const bool stack=top>40;
        int right=width-(stack?8:44);
        for (const auto& [id,size]:{std::pair{ZoomIn,26},{ZoomOut,26},{Actual,48},{Fit,142}}) {
            batch.place(GetDlgItem(window,id),right-size,top-34,size,29,dpi);
            right-=size+4;
        }
    }
    if (textControl) {
        batch.place(textControl,8,43,width-30,height-51,dpi,!loading);
        batch.place(textBar,width-22,43,14,height-51,dpi,!loading);
    }
    batch.apply();
    syncTextScroll();
    InvalidateRect(window,nullptr,FALSE);
}
void Viewer::syncTextScroll() {
    if (!textControl || !textBar) return;
    RECT r{};
    SendMessageW(textControl,EM_GETRECT,0,reinterpret_cast<LPARAM>(&r));
    const auto lines=static_cast<int>(SendMessageW(textControl,EM_GETLINECOUNT,0,0));
    const auto position=static_cast<int>(SendMessageW(textControl,EM_GETFIRSTVISIBLELINE,0,0));
    updateScrollbar(textBar,lines,(r.bottom-r.top)/lineHeight,position);
}
void Viewer::display(std::optional<Preview> image,std::wstring_view text,bool clipped) {
    if (!window) return;
    loading=false;
    limited=clipped;
    if (isImage && image) {
        caption=std::to_wstring(image->sourceWidth)+L" × "+std::to_wstring(image->sourceHeight)+L" px";
        if (limited) caption+=L" · "+std::wstring(tr(S::ScaledPreview));
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),static_cast<LONG>(image->width),-static_cast<LONG>(image->height),1,32};
        void* bits{};
        const auto rendered=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (!rendered) { error(); return; }
        memcpy(bits,image->pixels.data(),image->pixels.size());
        if (imageBits) DeleteObject(imageBits);
        imageBits=rendered;
        bitmap=Preview{image->width,image->height,image->sourceWidth,image->sourceHeight,{}};
    }
    if (!isImage) {
        if (clipped) caption=tr(S::PreviewTextClippedTitle);
        std::wstring display;
        display.reserve(text.size()+100);
        for (size_t i=0;i<text.size();++i) {
            if (text[i]==L'\n' && (!i || text[i-1]!=L'\r')) display+=L'\r';
            display+=text[i];
        }
        if (clipped) display+=L"\r\n\r\n["+std::wstring(tr(S::PreviewTextLimit))+L"]";
        SetWindowTextW(textControl,display.c_str());
        layout();
    }
    InvalidateRect(window,nullptr,FALSE);
}
void Viewer::error(const wchar_t* message) {
    loading=false;
    caption=message?message:tr(S::PreviewUnavailable);
    InvalidateRect(window,nullptr,FALSE);
}
void Viewer::paint(HDC dc) {
    RECT r=dimensions();
    const auto pal=Palette::resolve(theme);
    auto px=[&](int n){return MulDiv(n,dpi,96);};
    fill(dc,r,pal.paper);
    auto old=SelectObject(dc,font);
    std::wstring title=isImage?tr(S::Image):tr(S::Text);
    if (!caption.empty()) title+=L" · "+caption;
    const int toolbar=toolbarHeight();
    const int actions=isImage && toolbar<=px(40)?310:47;
    putText(dc,title,{px(11),0,std::max<LONG>(px(40),r.right-px(actions)),px(40)},
            DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,pal.ink);
    RECT body{px(8),toolbar+px(3),r.right-px(8),r.bottom-px(8)};
    fill(dc,{r.left,toolbar-1,r.right,toolbar},pal.border);
    if (bitmap && body.right>body.left && body.bottom>body.top) {
        const auto& source=*bitmap;
        const double fit=std::min(double(body.right-body.left)/source.sourceWidth,double(body.bottom-body.top)/source.sourceHeight);
        const double factor=manualZoom ? zoom : std::min(1.0,fit);
        const int width=std::max(1,static_cast<int>(source.sourceWidth*factor));
        const int height=std::max(1,static_cast<int>(source.sourceHeight*factor));
        const int dx=std::clamp(static_cast<int>(pan.x),-std::max(0,(width-static_cast<int>(body.right-body.left))/2),
                                   std::max(0,(width-static_cast<int>(body.right-body.left))/2));
        const int dy=std::clamp(static_cast<int>(pan.y),-std::max(0,(height-static_cast<int>(body.bottom-body.top))/2),
                                   std::max(0,(height-static_cast<int>(body.bottom-body.top))/2));
        const int left=(body.right+body.left-width)/2+dx, top=(body.bottom+body.top-height)/2+dy;
        int saved=SaveDC(dc);
        if (saved) IntersectClipRect(dc,body.left,body.top,body.right,body.bottom);
        fill(dc,body,pal.back);
        RECT shown{};
        RECT destination{left,top,left+width,top+height};
        if (IntersectRect(&shown,&destination,&body)) {
            const int tile=px(12);
            fill(dc,shown,pal.placeholder);
            SetDCBrushColor(dc,pal.sidebar);
            auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
            for (int y=shown.top;y<shown.bottom;y+=tile) for (int x=shown.left;x<shown.right;x+=tile)
                if ((((y-shown.top)/tile)+((x-shown.left)/tile))%2==0) {
                    RECT cell{x,y,std::min<LONG>(x+tile,shown.right),std::min<LONG>(y+tile,shown.bottom)};
                    FillRect(dc,&cell,brush);
                }
            if (auto memory=CreateCompatibleDC(dc)) {
                auto previous=SelectObject(memory,imageBits);
                AlphaBlend(dc,left,top,width,height,memory,0,0,source.width,source.height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
                SelectObject(memory,previous);
                DeleteDC(memory);
            }
        }
        if (saved) RestoreDC(dc,saved);
    } else if (loading || !caption.empty()) {
        putText(dc,loading ? tr(S::PreviewLoading) : caption,body,DT_CENTER|DT_SINGLELINE|DT_VCENTER,pal.muted);
    }
    SelectObject(dc,old);
}
void Viewer::pointer(HWND control,UINT message) {
    if (!floating) return;
    if (message==WM_MOUSELEAVE) {
        if (outside) outside();
    } else if (message==WM_MOUSEMOVE) {
#ifndef CS_UI_FIXTURE
        TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,control,0};
        TrackMouseEvent(&track);
#else
        (void)control;
#endif
        if (inside) inside();
    }
}
LRESULT CALLBACK Viewer::childProcedure(HWND control,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR state) {
    auto viewer=reinterpret_cast<Viewer*>(state);
    viewer->pointer(control,message);
    auto result=DefSubclassProc(control,message,w,l);
    if (control==viewer->textControl && (message==WM_KEYDOWN || message==WM_MOUSEWHEEL ||
        message==WM_LBUTTONUP || (message==WM_MOUSEMOVE && w&MK_LBUTTON) || message==WM_TIMER))
        viewer->syncTextScroll();
    return result;
}
LRESULT Viewer::dispatch(UINT msg,WPARAM w,LPARAM l) {
    switch (msg) {
    case WM_CREATE: {
        auto palette=Palette::resolve(theme);
        field=CreateSolidBrush(palette.paper);
        BOOL dark=GetRValue(palette.paper)<128;
        DwmSetWindowAttribute(window,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof dark);
        control(window,WC_BUTTONW,L"×",BS_OWNERDRAW|WS_TABSTOP,Dismiss);
        if (isImage) {
            control(window,WC_BUTTONW,tr(S::FitImage),BS_OWNERDRAW|WS_TABSTOP,Fit);
            control(window,WC_BUTTONW,L"100%",BS_OWNERDRAW|WS_TABSTOP,Actual);
            control(window,WC_BUTTONW,L"−",BS_OWNERDRAW|WS_TABSTOP,ZoomOut);
            control(window,WC_BUTTONW,L"+",BS_OWNERDRAW|WS_TABSTOP,ZoomIn);
        } else {
            textControl=control(window,WC_EDITW,L"",WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,TextArea);
            SendMessageW(textControl,EM_SETLIMITTEXT,500000,0);
            ShowWindow(textControl,SW_HIDE);
            textBar=control(window,WC_SCROLLBARW,L"",SBS_VERT|WS_TABSTOP,TextTrack);
            styleScrollbar(textBar,palette);
            ShowWindow(textBar,SW_HIDE);
        }
        for (HWND child=GetWindow(window,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            if (floating || child==textControl)
                SetWindowSubclass(child,childProcedure,1,reinterpret_cast<DWORD_PTR>(this));
        updateFont();
        layout();
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_WINDOWPOSCHANGING: {
        auto pos=reinterpret_cast<WINDOWPOS*>(l);
        if (!(pos->flags&SWP_NOSIZE)) pos->flags|=SWP_NOCOPYBITS;
        break;
    }
    case WM_SIZE: if (w!=SIZE_MINIMIZED) layout(); return 0;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={MulDiv(288,dpi,96),MulDiv(180,dpi,96)};
        return 0;
    case styledScroll:
        if (textControl && reinterpret_cast<HWND>(l)==textBar) {
            const auto firstLine=SendMessageW(textControl,EM_GETFIRSTVISIBLELINE,0,0);
            SendMessageW(textControl,EM_LINESCROLL,0,static_cast<LPARAM>(w)-firstLine);
            syncTextScroll();
        }
        return 0;
    case WM_DPICHANGED: {
        dpi=LOWORD(w);
        const auto bounds=reinterpret_cast<const RECT*>(l);
        updateFont();
        SetWindowPos(window,nullptr,bounds->left,bounds->top,bounds->right-bounds->left,
                     bounds->bottom-bounds->top,SWP_NOZORDER|SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_DRAWITEM: {
        const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        const auto p=Palette::resolve(theme);
        RECT r=item.rcItem;
        fill(item.hDC,r,p.paper);
        rounded(item.hDC,r,MulDiv(6,dpi,96),(item.itemState&ODS_SELECTED)?p.selected:p.back,p.border);
        auto previous=SelectObject(item.hDC,font);
        putText(item.hDC,controlText(item.hwndItem),r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,p.ink);
        if (item.itemState&ODS_FOCUS) { InflateRect(&r,-3,-3); DrawFocusRect(item.hDC,&r); }
        SelectObject(item.hDC,previous);
        return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        HDC painted=dc;
        auto buffer=IsRectEmpty(&ps.rcPaint)?nullptr:BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&painted);
        paint(buffer?painted:dc);
        if (buffer) EndBufferedPaint(buffer,TRUE);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(w)); return 0;
    case WM_MOUSEACTIVATE: return floating && isImage ? MA_NOACTIVATE : MA_ACTIVATE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: {
        auto dc=reinterpret_cast<HDC>(w);
        const auto p=Palette::resolve(theme);
        SetTextColor(dc,p.ink); SetBkColor(dc,p.paper);
        return reinterpret_cast<LRESULT>(field);
    }
    case WM_MOUSELEAVE: pointer(window,msg); return 0;
    case WM_MOUSEMOVE:
        pointer(window,msg);
        if (dragging) {
            pan={before.x+GET_X_LPARAM(l)-down.x,before.y+GET_Y_LPARAM(l)-down.y};
            InvalidateRect(window,nullptr,FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (isImage && bitmap) {
            down={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if (down.y>=toolbarHeight()) { before=pan; dragging=true; SetCapture(window); }
        }
        return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (dragging) { dragging=false; if (GetCapture()==window) ReleaseCapture(); }
        return 0;
    case WM_MOUSEWHEEL:
        if (!isImage && textControl) {
            textWheel+=GET_WHEEL_DELTA_WPARAM(w);
            const int steps=textWheel/WHEEL_DELTA;
            textWheel%=WHEEL_DELTA;
            if (steps) { SendMessageW(textControl,EM_LINESCROLL,0,-steps*3); syncTextScroll(); }
            return 0;
        }
        if (GET_WHEEL_DELTA_WPARAM(w))
            PostMessageW(window,WM_COMMAND,GET_WHEEL_DELTA_WPARAM(w)>0?ZoomIn:ZoomOut,0);
        return 0;
    case WM_COMMAND:
        if (LOWORD(w)==Dismiss) { PostMessageW(window,WM_CLOSE,0,0); return 0; }
        if (isImage && bitmap && LOWORD(w)>=Fit && LOWORD(w)<=ZoomOut) {
            if (!manualZoom) {
                auto r=dimensions();
                zoom=std::min({1.0,double(std::max(1L,r.right-MulDiv(16,dpi,96)))/bitmap->sourceWidth,
                              double(std::max(1L,r.bottom-toolbarHeight()-MulDiv(11,dpi,96)))/bitmap->sourceHeight});
            }
            manualZoom=LOWORD(w)!=Fit;
            if (LOWORD(w)==Actual) zoom=1.0;
            if (LOWORD(w)==ZoomIn) zoom=std::clamp(zoom*1.20,0.01,6.0);
            if (LOWORD(w)==ZoomOut) zoom=std::clamp(zoom/1.20,0.01,6.0);
            if (LOWORD(w)==Fit || LOWORD(w)==Actual) pan={};
            if (manualZoom && !improved && bitmap->width<bitmap->sourceWidth && zoom*bitmap->sourceWidth>bitmap->width) {
                improved=true;
                if (requestQuality) requestQuality();
            }
            InvalidateRect(window,nullptr,FALSE);
            return 0;
        }
        break;
    case WM_CLOSE: {
        auto handler=close;
        if (handler) handler();
        return 0;
    }
    case WM_NCDESTROY: {
        auto original=window;
        window=nullptr;
        return DefWindowProcW(original,msg,w,l);
    }
    }
    return DefWindowProcW(window,msg,w,l);
}
LRESULT CALLBACK Viewer::procedure(HWND window,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_NCCREATE) {
        auto state=static_cast<Viewer*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        state->window=window;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
    }
    auto self=reinterpret_cast<Viewer*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!self) return DefWindowProcW(window,m,w,l);
    try { return self->dispatch(m,w,l); }
    catch (...) { journalEvent(LogLevel::Warn,"Preview","Viewer window operation failed"); return 0; }
}
}
