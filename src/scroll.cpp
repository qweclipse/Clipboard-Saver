
#include "app.h"
#include <uxtheme.h>
#include <algorithm>
#include <cmath>

namespace cs {
void PixelScroll::bounds(int maximum) {
    limit = std::max(0,maximum);
    position = std::clamp(position,0,limit);
    target = std::clamp(target,0,limit);
    origin = std::clamp(origin,0,limit);
    if (position == target) running = false;
}
void PixelScroll::jump(int pixels) {
    position = target = origin = std::clamp(pixels,0,limit);
    running = false;
}
bool PixelScroll::advance(uint64_t now, unsigned duration) {
    if (!running) return false;
    const auto elapsed = now - started;
    if (elapsed >= duration) { jump(target); return false; }
    const double rest = 1.0 - static_cast<double>(elapsed)/duration;
    position = static_cast<int>(std::lround(target + (origin-target)*rest*rest*rest));
    return true;
}
void PixelScroll::wheel(int delta, int distance, uint64_t now, bool animate, unsigned duration) {
    advance(now,duration);
    if ((remainder < 0 && delta > 0) || (remainder > 0 && delta < 0)) remainder = 0;
    const int scaled = remainder + delta * distance;
    const int step = scaled / WHEEL_DELTA;
    remainder = scaled % WHEEL_DELTA;
    if (!step) return;
    if ((step > 0 && target > position) || (step < 0 && target < position)) target = position;
    target = std::clamp(target-step,0,limit);
    if (!animate || target == position) { jump(target); return; }
    origin = position;
    started = now;
    running = true;
}
int App::rowHeight() const { return std::max(1,MulDiv(compact ? 80 : 112,dpi,96)); }
RECT App::historyRect(size_t index) const {
    RECT bounds{};
    GetClientRect(list,&bounds);
    bounds.top = static_cast<LONG>(index)*rowHeight()-scroll.position;
    bounds.bottom = bounds.top+rowHeight();
    return bounds;
}
void App::syncScroll() {
    if (!list || !scrollbar) return;
    RECT viewport{};
    GetClientRect(list,&viewport);
    const int content = static_cast<int>(visible.size())*rowHeight();
    scroll.bounds(content-viewport.bottom);
    updateScrollbar(scrollbar,content,viewport.bottom,scroll.position);
    if (!scroll.running) KillTimer(window,scrollTimer);
}
void App::paintHistory(HDC dc, bool buffered) {
    if (!dc) return;
    RECT bounds{};
    GetClientRect(list,&bounds);
    RECT dirty{};
    GetClipBox(dc,&dirty);
    IntersectRect(&dirty,&dirty,&bounds);
    HDC dest = dc;
    auto buffer = buffered && !IsRectEmpty(&dirty)
        ? BeginBufferedPaint(dc,&dirty,BPBF_COMPATIBLEBITMAP,nullptr,&dest) : nullptr;
    if (!buffer) dest = dc;
    fill(dest,bounds,palette.back);
    const auto selection = SendMessageW(list,LB_GETCURSEL,0,0);
    const auto rowPixels=rowHeight();
    const size_t top=static_cast<size_t>((scroll.position+std::max(0L,dirty.top))/rowPixels);
    for (size_t index = top; index < visible.size(); ++index) {
        RECT rect=bounds;
        rect.top=static_cast<LONG>(index)*rowPixels-scroll.position;
        rect.bottom=rect.top+rowPixels;
        if (rect.top>=dirty.bottom) break;
        DRAWITEMSTRUCT item{};
        item.CtlID=List;
        item.itemID=static_cast<UINT>(index);
        item.hwndItem=list;
        item.hDC=dest;
        item.rcItem=rect;
        if (selection == static_cast<LRESULT>(index)) item.itemState = ODS_SELECTED | (GetFocus()==list ? ODS_FOCUS : 0);
        draw(item);
    }
    if (visible.empty()) paintEmpty(dest);
    if (buffer) EndBufferedPaint(buffer,TRUE);
}
void App::scrollInput(int command, int delta) {
    RECT viewport{};
    GetClientRect(list,&viewport);
    const int page = std::max(1, static_cast<int>(viewport.bottom));
    bool smooth=false;
    BOOL animations=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animations,0);
    int before=scroll.position;
    if (command == -1) {
        UINT lines=3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
        if (!lines) return;
        int distance=lines==WHEEL_PAGESCROLL ? page : MulDiv(dpi,static_cast<int>(std::min(lines,20u))*34,96);
        scroll.wheel(delta,MulDiv(distance,settings.scrollSpeed,100),GetTickCount64(),
                     settings.smoothScroll && animations,settings.scrollDuration);
        smooth=scroll.running;
    } else {

        switch (command) {
        case SB_LINEUP: scroll.jump(before-MulDiv(36,dpi,96)); break;
        case SB_LINEDOWN: scroll.jump(before+MulDiv(36,dpi,96)); break;
        case SB_PAGEUP: scroll.jump(before-page); break;
        case SB_PAGEDOWN: scroll.jump(before+page); break;
        case SB_TOP: scroll.jump(0); break;
        case SB_BOTTOM: scroll.jump(scroll.limit); break;
        case SB_THUMBPOSITION: case SB_THUMBTRACK: scroll.jump(delta); break;
        default: return;
        }
    }
    if (smooth || scroll.position!=before) {
        closeHover();
        highlightRow(-1,0);
        syncScroll();
        if (scroll.position!=before) InvalidateRect(list,nullptr,FALSE);
        if (smooth) {
            SetTimer(window,scrollTimer,15,nullptr);
        } else SetTimer(window,viewTimer,55,nullptr);
    }
}
void App::scrollFrame() {
    if (!IsWindowVisible(window)) { scroll.jump(scroll.position); KillTimer(window,scrollTimer); return; }
    const int before=scroll.position;
    scroll.advance(GetTickCount64(),settings.scrollDuration);
    syncScroll();
    if (scroll.position!=before) InvalidateRect(list,nullptr,FALSE);
    if (scroll.running) SetTimer(window,scrollTimer,15,nullptr);
    else {
        journalEvent(LogLevel::Debug,"Scrolling","Wheel transition completed");
        SetTimer(window,viewTimer,45,nullptr);
    }
}
void App::revealSelection() {
    const auto index=SendMessageW(list,LB_GETCURSEL,0,0);
    if (index<0 || static_cast<size_t>(index)>=visible.size()) return;
    RECT bounds{};
    GetClientRect(list,&bounds);
    const auto row=historyRect(static_cast<size_t>(index));
    if (row.top<0) scroll.jump(scroll.position+row.top);
    else if (row.bottom>bounds.bottom) scroll.jump(scroll.position+row.bottom-bounds.bottom);
    syncScroll();
    InvalidateRect(list,nullptr,FALSE);
}
}
