#include "app.h"
#include <windowsx.h>

namespace cs {
void ChildLayout::place(HWND child,int x,int y,int width,int height,UINT dpi,bool shown) {
    if (!child) return;
    const bool wasShown=(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=0;
    if (!shown && !wasShown) return;
    RECT bounds{MulDiv(x,dpi,96),MulDiv(y,dpi,96),0,0};
    bounds.right=bounds.left+MulDiv(std::max(0,width),dpi,96);
    bounds.bottom=bounds.top+MulDiv(std::max(0,height),dpi,96);
    RECT old{};
    GetWindowRect(child,&old);
    MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&old),2);
    UINT flags=SWP_NOACTIVATE|SWP_NOZORDER;
    if (shown==wasShown && EqualRect(&bounds,&old)) return;
    if (!shown) flags|=SWP_HIDEWINDOW|SWP_NOMOVE|SWP_NOSIZE;
    else {
        if (!wasShown) flags|=SWP_SHOWWINDOW|SWP_NOCOPYBITS;
        if (bounds.left==old.left && bounds.top==old.top) flags|=SWP_NOMOVE;
        if (bounds.right-bounds.left==old.right-old.left && bounds.bottom-bounds.top==old.bottom-old.top)
            flags|=SWP_NOSIZE;
        else flags|=SWP_NOCOPYBITS;
    }
    if (redraw==ChildRedraw::AfterBatch) flags|=SWP_NOREDRAW|SWP_NOCOPYBITS;
    children.push_back({child,bounds,wasShown?old:RECT{},flags});
}
void ChildLayout::apply() {
    if (children.empty()) return;
    HDWP batch=BeginDeferWindowPos(static_cast<int>(children.size()));
    if (batch) for (const auto& child:children) {
        const auto& r=child.bounds;
        batch=DeferWindowPos(batch,child.window,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,child.flags);
        if (!batch) break;
    }
    if (!batch || !EndDeferWindowPos(batch)) for (const auto& child:children) {
        const auto& r=child.bounds;
        SetWindowPos(child.window,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,child.flags);
    }
    if (redraw==ChildRedraw::Native) return;
    // Repaint the exposed parent and moved controls after the final sibling geometry is in place.
    for (const auto& child:children) {
        if (!IsRectEmpty(&child.exposed)) InvalidateRect(parent,&child.exposed,FALSE);
        if (!(child.flags&SWP_HIDEWINDOW))
            RedrawWindow(child.window,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME|RDW_ALLCHILDREN);
    }
}
namespace {
constexpr UINT_PTR scrollSubclass=122;
struct Track {
    Palette colors{};
    int content=1,page=1,position=0,grab=-1;
    bool over=false;
    int limit() const { return std::max(0,content-page); }

    RECT thumb(HWND hwnd) const {
        RECT r{};
        GetClientRect(hwnd,&r);
        const LONG inset=MulDiv(2,GetDpiForWindow(hwnd),96);
        const LONG available=std::max(0L,r.bottom-2*inset);
        const LONG height=std::clamp<LONG>(MulDiv(available,page,std::max(page,content)),
            std::min<LONG>(available,MulDiv(22,GetDpiForWindow(hwnd),96)),available);
        r.top=inset+(limit()?MulDiv(available-height,position,limit()):0);
        r.bottom=r.top+height;
        return r;
    }
    void paint(HWND hwnd,HDC dc) const {
        RECT bounds{};
        GetClientRect(hwnd,&bounds);
        fill(dc,bounds,colors.back);
        if (!limit()) return;
        auto r=thumb(hwnd);
        const auto dpi=GetDpiForWindow(hwnd);
        const bool active=over || grab>=0 || GetFocus()==hwnd;
        const LONG width=std::min<LONG>(bounds.right,MulDiv(active?8:5,dpi,96));
        r.left=(bounds.right-width)/2;
        r.right=r.left+width;
        rounded(dc,r,width,active?colors.muted:colors.border,active?colors.muted:colors.border);
        if (GetFocus()==hwnd) paintFocus(hwnd,dc,bounds,colors,dpi);
    }
    void change(HWND hwnd,int value) const {
        SendMessageW(GetParent(hwnd),styledScroll,std::clamp(value,0,limit()),reinterpret_cast<LPARAM>(hwnd));
    }
};
LRESULT CALLBACK trackProc(HWND window,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto track=reinterpret_cast<Track*>(data);
    switch (msg) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(window,trackProc,id);
        delete track;
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(window,&ps);
        track->paint(window,dc);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: track->paint(window,reinterpret_cast<HDC>(w)); return 0;
    case WM_MOUSEMOVE: {
        if (!track->over) {
            track->over=true;
            TRACKMOUSEEVENT event{sizeof event,TME_LEAVE,window,0};
            TrackMouseEvent(&event);
            InvalidateRect(window,nullptr,FALSE);
        }
        if (track->grab>=0) {
            RECT client{};
            GetClientRect(window,&client);
            const auto tip=track->thumb(window);
            const auto inset=MulDiv(2,GetDpiForWindow(window),96);
            const auto travel=std::max(1L,client.bottom-2*inset-(tip.bottom-tip.top));
            track->change(window,MulDiv(GET_Y_LPARAM(l)-track->grab-inset,track->limit(),travel));
        }
        return 0;
    }
    case WM_MOUSELEAVE: track->over=false; InvalidateRect(window,nullptr,FALSE); return 0;
    case WM_LBUTTONDOWN:
        if (track->limit()) {
#ifndef CS_UI_FIXTURE
            SetFocus(window);
#endif
            const auto tip=track->thumb(window);
            const int y=GET_Y_LPARAM(l);
            if (y>=tip.top && y<tip.bottom) {
                track->grab=y-tip.top;
#ifndef CS_UI_FIXTURE
                SetCapture(window);
#endif
                InvalidateRect(window,nullptr,FALSE);
            } else track->change(window,track->position+(y<tip.top?-track->page:track->page));
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture()==window) ReleaseCapture();
        track->grab=-1;
        InvalidateRect(window,nullptr,FALSE);
        return 0;
    case WM_CAPTURECHANGED:
        track->grab=-1;
        InvalidateRect(window,nullptr,FALSE);
        break;
    case WM_SETFOCUS: case WM_KILLFOCUS: InvalidateRect(window,nullptr,FALSE); break;
    case WM_MOUSEWHEEL: return SendMessageW(GetParent(window),msg,w,l);
    case WM_KEYDOWN: {
        const int line=MulDiv(28,GetDpiForWindow(window),96);
        int next=track->position;
        switch (w) {
        case VK_UP: next-=line; break;
        case VK_DOWN: next+=line; break;
        case VK_PRIOR: next-=track->page; break;
        case VK_NEXT: next+=track->page; break;
        case VK_HOME: next=0; break;
        case VK_END: next=track->limit(); break;
        default: return DefSubclassProc(window,msg,w,l);
        }
        track->change(window,next);
        return 0;
    }
    }
    return DefSubclassProc(window,msg,w,l);
}
}
void styleScrollbar(HWND window,const Palette& palette) {
    if (!window) return;
    DWORD_PTR data{};
    if (GetWindowSubclass(window,trackProc,scrollSubclass,&data)) {
        reinterpret_cast<Track*>(data)->colors=palette;
        InvalidateRect(window,nullptr,FALSE);
    } else {
        auto state=std::make_unique<Track>();
        state->colors=palette;
        if (SetWindowSubclass(window,trackProc,scrollSubclass,reinterpret_cast<DWORD_PTR>(state.get()))) state.release();
    }
}
void updateScrollbar(HWND window,int content,int page,int position) {
    if (!window) return;
    content=std::max(1,content);
    page=std::max(1,page);
    position=std::clamp(position,0,std::max(0,content-page));
    DWORD_PTR data{};
    if (GetWindowSubclass(window,trackProc,scrollSubclass,&data)) {
        auto& bar=*reinterpret_cast<Track*>(data);
        if (bar.content==content && bar.page==page && bar.position==position) return;
        bar.content=content; bar.page=page; bar.position=position;
    }
    SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS|SIF_DISABLENOSCROLL};
    info.nMax=content-1;
    info.nPage=page;
    info.nPos=position;
    SetScrollInfo(window,SB_CTL,&info,FALSE);
    InvalidateRect(window,nullptr,FALSE);
}
}
