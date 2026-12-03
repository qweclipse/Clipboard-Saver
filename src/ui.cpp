
#include "app.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <cmath>

namespace cs {
namespace {
LRESULT CALLBACK buttonPaint(HWND button, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (msg==WM_ERASEBKGND) return 1;
    if (msg==WM_PAINT || msg==WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        auto dc=msg==WM_PAINT?BeginPaint(button,&ps):reinterpret_cast<HDC>(w);
        if (dc) {
            auto paint=dc;
            auto buffer=msg==WM_PAINT && !IsRectEmpty(&ps.rcPaint)
                ?BeginBufferedPaint(dc,&ps.rcPaint,BPBF_COMPATIBLEBITMAP,nullptr,&paint):nullptr;
            DRAWITEMSTRUCT item{};
            item.CtlType=ODT_BUTTON;
            item.CtlID=GetDlgCtrlID(button);
            item.itemAction=ODA_DRAWENTIRE;
            item.itemState=(SendMessageW(button,BM_GETSTATE,0,0)&BST_PUSHED)?ODS_SELECTED:0;
            if (GetFocus()==button) item.itemState|=ODS_FOCUS;
            if (!IsWindowEnabled(button)) item.itemState|=ODS_DISABLED;
            item.hwndItem=button;
            item.hDC=buffer?paint:dc;
            GetClientRect(button,&item.rcItem);
            SendMessageW(GetParent(button),WM_DRAWITEM,item.CtlID,reinterpret_cast<LPARAM>(&item));
            if (buffer) EndBufferedPaint(buffer,TRUE);
        }
        if (msg==WM_PAINT) EndPaint(button,&ps);
        return 0;
    }
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(button,buttonPaint,id);
    const auto result=DefSubclassProc(button,msg,w,l);
    if (msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_UPDATEUISTATE)
        InvalidateRect(button,nullptr,FALSE);
    return result;
}
LRESULT CALLBACK hoverTrack(HWND control,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR inside) {
    if (msg==WM_MOUSEMOVE && !inside && IsWindowEnabled(control)) {
        TRACKMOUSEEVENT event{sizeof event,TME_LEAVE,control,0};
#ifdef CS_UI_FIXTURE
        const bool tracking=!fixtureDwm() || TrackMouseEvent(&event); // Off-screen tests supply the leave message.
#else
        const bool tracking=TrackMouseEvent(&event)!=FALSE;
#endif
        if (tracking) {
            SetWindowSubclass(control,hoverTrack,id,1);
            InvalidateRect(control,nullptr,FALSE);
        }
    } else if (inside && (msg==WM_MOUSELEAVE || (msg==WM_SHOWWINDOW && !w) || (msg==WM_ENABLE && !w))) {
        SetWindowSubclass(control,hoverTrack,id,0);
        InvalidateRect(control,nullptr,FALSE);
    } else if (msg==WM_NCDESTROY) RemoveWindowSubclass(control,hoverTrack,id);
    // The custom hover is already drawn. Native tracking is only needed for a captured press.
    if (msg==WM_MOUSELEAVE || (msg==WM_MOUSEMOVE && !(w&MK_LBUTTON) && GetCapture()!=control)) return 0;
    return DefSubclassProc(control,msg,w,l);
}
}

Palette Palette::resolve(int theme) {
    HIGHCONTRASTW contrast{sizeof contrast};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0);
    if (contrast.dwFlags & HCF_HIGHCONTRASTON)
        return {GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_WINDOWTEXT),
                GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_HIGHLIGHT),
                GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_HIGHLIGHTTEXT), GetSysColor(COLOR_WINDOW),
                GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_3DFACE), GetSysColor(COLOR_HOTLIGHT)};
    DWORD light = 1, bytes = sizeof light;
    if (!theme) RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    if (theme == 2 || (!theme && !light))
        return {RGB(26,29,36), RGB(38,42,52), RGB(238,242,249), RGB(174,187,206), RGB(71,82,102),
                RGB(125,186,255), RGB(36,64,101), RGB(236,245,255), RGB(28,33,43), RGB(31,36,47),
                RGB(49,57,72), RGB(28,65,108)};
    return {RGB(247,248,252), RGB(253,254,255), RGB(22,32,49), RGB(76,90,110), RGB(219,226,236),
            RGB(17,103,218), RGB(225,238,255), RGB(16,58,116), RGB(239,243,250), RGB(231,236,246),
            RGB(237,243,252), RGB(204,224,252)};
}

void putText(HDC dc, std::wstring_view value, RECT bounds, UINT flags, COLORREF color) {
    if (value.empty() || bounds.right <= bounds.left || bounds.bottom <= bounds.top) return;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value.data(), static_cast<int>(value.size()), &bounds, flags | DT_NOPREFIX);
}
void fill(HDC dc, RECT rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void rounded(HDC dc, RECT bounds, int radius, COLORREF brush, COLORREF pen) {
    auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, brush);
    SetDCPenColor(dc, pen);
    RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}
void paintHistoryIndicator(const DRAWITEMSTRUCT& item, HistoryState state, const Palette& palette, HFONT font, UINT dpi) {
    auto bounds=item.rcItem;
    const int dot=MulDiv(7,dpi,96);
    const int y=(bounds.top+bounds.bottom-dot)/2;
    const bool dark=GetRValue(palette.back)<128;
    const auto color=state==HistoryState::Enabled?(dark?RGB(114,181,139):RGB(60,129,83)):
        state==HistoryState::Disabled?(dark?RGB(212,129,134):RGB(173,69,75)):palette.muted;
    fill(item.hDC,bounds,palette.back);
    rounded(item.hDC,{bounds.left,y,bounds.left+dot,y+dot},dot,color,color);
    bounds.left+=dot+MulDiv(7,dpi,96);
    const auto old=SelectObject(item.hDC,font);
    putText(item.hDC,controlText(item.hwndItem),bounds,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,palette.muted);
    SelectObject(item.hDC,old);
}
HWND control(HWND host, const wchar_t* cls, const wchar_t* label, DWORD style, int id, DWORD ex) {
    auto window = CreateWindowExW(ex, cls, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
        host, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (window && wcscmp(cls,WC_BUTTONW)==0 && (style&BS_TYPEMASK)==BS_OWNERDRAW) {
        SetWindowSubclass(window,buttonPaint,1,0);
        trackHover(window);
    }
    return window;
}
void trackHover(HWND window) {
    SetWindowSubclass(window,hoverTrack,1,0);
}
bool hovered(HWND window) {
    DWORD_PTR on{};
    return GetWindowSubclass(window,hoverTrack,1,&on) && on!=0;
}
void paintFocus(HWND window,HDC dc,RECT bounds,const Palette& palette,UINT dpi) {
    if (SendMessageW(window,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS) return;
    InflateRect(&bounds,-MulDiv(3,dpi,96),-MulDiv(3,dpi,96));
    if (IsRectEmpty(&bounds)) return;
    if (palette.back==palette.paper && palette.ink==palette.border) {
        DrawFocusRect(dc,&bounds);
        return;
    }
    const auto pen=SelectObject(dc,GetStockObject(DC_PEN));
    const auto brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    SetDCPenColor(dc,palette.accent);
    const int radius=MulDiv(7,dpi,96);
    RoundRect(dc,bounds.left,bounds.top,bounds.right,bounds.bottom,radius,radius);
    SelectObject(dc,brush);
    SelectObject(dc,pen);
}
std::wstring controlText(HWND window) {
    std::wstring text(GetWindowTextLengthW(window) + 1, L'\0');
    text.resize(GetWindowTextW(window, text.data(), static_cast<int>(text.size())));
    return text;
}
void moveControl(HWND parent, int id, int x, int y, int width, int height, UINT dpi,bool redraw) {
    SetWindowPos(GetDlgItem(parent,id),nullptr,MulDiv(x,dpi,96),MulDiv(y,dpi,96),
                 MulDiv(std::max(0,width),dpi,96),MulDiv(std::max(0,height),dpi,96),
                 SWP_NOZORDER|SWP_NOACTIVATE|(redraw?0:SWP_NOCOPYBITS|SWP_NOREDRAW));
}
HFONT uiFont(UINT dpi, bool bold, int points) {
    return CreateFontW(-MulDiv(points, dpi, 72), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
}
int measureText(HFONT font, std::wstring_view value) {
    HDC dc = GetDC(nullptr);
    if (!dc) return 0;
    auto old = SelectObject(dc, font);
    SIZE extent{};
    GetTextExtentPoint32W(dc, value.data(), static_cast<int>(value.size()), &extent);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    return extent.cx;
}
RECT cardBounds(RECT r, UINT dpi) {
    auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
    r.left += px(1); r.right -= px(9); r.top += px(5); r.bottom -= px(5);
    return r;
}
RECT cardAction(RECT card,UINT dpi,int action,bool compact) {
    auto px=[dpi](int v){return MulDiv(v,dpi,96);};
    const int size=px(compact?28:33);
    LONG right=card.right-px(6)-(compact?0:action==1?size:0);
    LONG y=card.top+px(compact?5:9)+(compact && action==2?size+px(3):0);
    return {right-size,y,right,y+size};
}
RECT cardThumbnail(RECT card,UINT dpi,bool compact,bool image) {
    auto px=[dpi](int v){return MulDiv(v,dpi,96);};
    const auto width=std::min<LONG>(px(compact?112:146),(card.right-card.left)*3/10);
    return {card.left+px(10),card.top+px(compact?7:10),
        card.left+(image?width:px(compact?67:83)),card.bottom-px(compact?7:10)};
}

void App::updateTheme() {
    palette = Palette::resolve(settings.theme);
    if (pane) DeleteObject(pane);
    if (backBrush) DeleteObject(backBrush);
    pane = CreateSolidBrush(palette.paper);
    backBrush = CreateSolidBrush(palette.back);
    if (font) DeleteObject(font);
    if (bold) DeleteObject(bold);
    font = uiFont(dpi);
    bold = uiFont(dpi, true);
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    BOOL dark = GetRValue(palette.back) < 128;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    toolbarWidths[0]=0;
    styleScrollbar(scrollbar,palette);
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN);
}
void App::layout() {
    RECT client{};
    GetClientRect(window,&client);
    const int width=MulDiv(client.right,96,dpi),height=MulDiv(client.bottom,96,dpi);
    if (width<=0 || height<=0) return;
    if (!toolbarWidths[0]) {
        constexpr S captions[]{S::Manual,S::Automatic,S::Refresh,S::Search,S::HistoryEnable};
        for (size_t i=0;i<std::size(captions);++i)
            toolbarWidths[i]=MulDiv(measureText(font,tr(captions[i])),96,dpi);
    }
    ChildLayout batch(window);
    auto place=[&](int id,int x,int y,int w,int h,bool shown=true) {
        batch.place(GetDlgItem(window,id),x,y,w,h,dpi,shown);
    };
    const int side=compact?0:166, margin=compact?9:14, gap=compact?6:8, button=34;
    const int manual=toolbarWidths[0]+(compact?39:43), autoSave=toolbarWidths[1]+(compact?39:43);
    const int refresh=compact?34:toolbarWidths[2]+40;
    const bool wrap=width<manual+autoSave+refresh+toolbarWidths[3]+(compact?115:135);
    const int historyTop=wrap?86:49;
    toolbarHeight=historyTop+26;
    const int listTop=toolbarHeight+(compact?5:10);
    const int footer=compact?5:51;
    const int scrollbarWidth=14;
    place(Manual,margin,10,manual,button);
    place(Automatic,margin+manual+gap,10,autoSave,button);
    const int settingsX=width-margin-38;
    place(SettingsButton,settingsX,10,38,button);
    const int searchX=wrap?margin:margin+manual+autoSave+2*gap;
    const int searchY=wrap?49:10;
    const int refreshX=(wrap?width-margin:settingsX-gap)-refresh;
    searchFrame={MulDiv(searchX,dpi,96),MulDiv(searchY,dpi,96),
        MulDiv(std::max(searchX+1,refreshX-gap),dpi,96),MulDiv(searchY+button,dpi,96)};
    place(SearchBox,searchX+28,searchY+7,refreshX-searchX-gap-33,20);
    place(Refresh,refreshX,searchY,refresh,button);
    for (int id=All;id<=Recent;++id)
        place(id,10,listTop+4+(id-All)*37,side-19,34,!compact);
    place(List,side+margin,listTop,width-side-margin*2-scrollbarWidth,height-listTop-footer);
    place(Scrollbar,width-margin-scrollbarWidth,listTop,scrollbarWidth,height-listTop-footer);
    const int systemWidth=toolbarWidths[4]+20;
    const int indicatorWidth=std::min(222,width-2*margin-systemWidth-12);
    place(HistoryIndicator,margin+3,historyTop,indicatorWidth,22);
    place(SystemSettings,margin+indicatorWidth+9,historyTop,systemWidth,22,historyState==HistoryState::Disabled);
    place(Status,margin,compact?listTop:height-23,width-margin*2,
          compact?26:18,GetWindowTextLengthW(status)>0);
    batch.apply();
    const auto row=rowHeight();
    if (SendMessageW(list,LB_GETITEMHEIGHT,0,0)!=row) SendMessageW(list,LB_SETITEMHEIGHT,0,row);
    syncScroll();
    InvalidateRect(window,nullptr,FALSE);
    if (IsWindowVisible(window) && !resizing) SetTimer(window,viewTimer,70,nullptr);
}
void App::paintChrome(HDC dc) {
    const auto px = [this](int v) { return MulDiv(v,dpi,96); };
    RECT client{};
    GetClientRect(window, &client);
    const LONG footer=client.bottom-(compact?0:px(49));
    const LONG top = px(toolbarHeight);
    fill(dc,client,palette.back);
    if (!compact) fill(dc,{0,top,px(166),footer},palette.sidebar);
    fill(dc,{0,top-1,client.right,top},palette.border);
    if (!compact) fill(dc,{px(166)-1,top,px(166),footer},palette.border);
    rounded(dc,searchFrame,px(10),palette.paper,GetFocus()==edit?palette.accent:palette.border);
    drawIcon(dc,Glyph::Search,searchFrame.left+px(8),searchFrame.top+px(9),px(16),palette.muted);
    if (compact) return;
    fill(dc,{0,footer,client.right,client.bottom},palette.sidebar);
    fill(dc,{0,footer,client.right,footer+1},palette.border);
    drawIcon(dc,Glyph::Info,px(14),footer+px(8),px(15),palette.muted);
    auto old = SelectObject(dc,font);
    auto shortcut = keyLabel(settings.keys[OpenKey]);
    auto widthOf = [dc](std::wstring_view label) {
        SIZE size{};
        GetTextExtentPoint32W(dc,label.data(),static_cast<int>(label.size()),&size);
        return size.cx;
    };
    int keyWidth = widthOf(shortcut) + px(16);
    RECT key{client.right - px(13) - keyWidth,footer+px(5),client.right-px(13),footer+px(25)};
    rounded(dc,key,px(8),palette.paper,palette.border);
    putText(dc,shortcut,key,DT_CENTER | DT_VCENTER | DT_SINGLELINE,palette.ink);
    const auto mode = tr(paused ? S::ModePausedShort : settings.automatic ? S::ModeAutoShort : S::ModeManualShort);
    const auto modeWidth = widthOf(mode) + px(18);
    RECT badge{key.left-px(9)-modeWidth,key.top,key.left-px(9),key.bottom};
    rounded(dc,badge,px(9),palette.selected,palette.selected);
    putText(dc,mode,badge,DT_CENTER | DT_VCENTER | DT_SINGLELINE,palette.accentText);
    putText(dc,tr(sourceStatus),{px(36),footer+px(4),badge.left-px(10),footer+px(27)},
        DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS,palette.muted);
    SelectObject(dc,old);
}
void App::paintEmpty(HDC dc) {
    if (!visible.empty() || (listing && sourceStatus!=S::HistoryLoading)) return;
    RECT rect{};
    GetClientRect(list,&rect);
    if (rect.bottom < MulDiv(86,dpi,96)) return;
    auto old = SelectObject(dc,bold);
    LONG top = rect.bottom / 2 - MulDiv(28,dpi,96);
    drawIcon(dc,Glyph::Clipboard,(rect.right-MulDiv(22,dpi,96))/2,top-MulDiv(30,dpi,96),MulDiv(22,dpi,96),palette.muted);
    auto title = sourceStatus==S::HistoryLoading?sourceStatus:
        (query.empty() || showingCurrent)?(sourceStatus==S::HistorySource?S::CategoryEmpty:sourceStatus):S::NoMatches;
    putText(dc,tr(title),{4,top,rect.right-4,top+MulDiv(35,dpi,96)},
            DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,palette.ink);
    if (!query.empty() && sourceStatus!=S::HistoryLoading) {
        SelectObject(dc,font);
        putText(dc,tr(S::SearchEmptyHint),{4,top+MulDiv(32,dpi,96),rect.right-4,top+MulDiv(53,dpi,96)},
            DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS,palette.muted);
    }
    SelectObject(dc,old);
}
void App::draw(const DRAWITEMSTRUCT& item) {
    const auto px = [this](int value) { return MulDiv(value, dpi, 96); };
    auto dc = item.hDC;
    RECT rect = item.rcItem;
    if (item.CtlID==HistoryIndicator) {
        paintHistoryIndicator(item,historyState,palette,font,dpi);
        return;
    }
    auto old = SelectObject(dc, font);
    if (item.CtlID==SystemSettings) {
        const auto face=(item.itemState&ODS_SELECTED)?palette.pressed:
            hovered(item.hwndItem)?palette.hover:palette.paper;
        fill(dc,rect,palette.back);
        rounded(dc,rect,px(7),face,palette.border);
        putText(dc,tr(S::HistoryEnable),rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE,palette.ink);
        if (item.itemState&ODS_FOCUS) paintFocus(item.hwndItem,dc,rect,palette,dpi);
        SelectObject(dc,old);
        return;
    }
    if (item.CtlID != List) {
        const bool side = item.CtlID >= All && item.CtlID <= Recent;
        const bool active = (item.CtlID == Manual && !settings.automatic) ||
            (item.CtlID == Automatic && settings.automatic) || (side && static_cast<int>(item.CtlID) == category);
        const bool pressed=(item.itemState&ODS_SELECTED)!=0;
        const bool highlight=hovered(item.hwndItem);
        const auto surface=side?palette.sidebar:palette.back;
        fill(dc,rect,surface);
        if (active || pressed || highlight || (!side && item.CtlID>=Refresh)) {
            const auto face=pressed?palette.pressed:active?palette.selected:highlight?palette.hover:palette.paper;
            rounded(dc,rect,px(10),face,active?palette.selected:side?face:palette.border);
        }
        Glyph glyph = Glyph::Clipboard;
        switch (item.CtlID) {
        case Automatic: glyph = Glyph::Cloud; break;
        case Refresh: glyph = Glyph::Refresh; break;
        case SettingsButton: glyph = Glyph::Settings; break;
        case All: glyph = Glyph::Grid; break;
        case Images: glyph = Glyph::Image; break;
        case Text: glyph = Glyph::Text; break;
        case Favorites: glyph = Glyph::Star; break;
        case Recent: glyph = Glyph::Recent; break;
        }
        auto color = active ? palette.accent : palette.ink;
        const bool iconOnly=item.CtlID==SettingsButton || (compact && item.CtlID==Refresh);
        const int iconX=iconOnly?(rect.left+rect.right-px(17))/2:rect.left+px(9);
        drawIcon(dc,glyph,iconX,(rect.top+rect.bottom-px(17))/2,px(17),color);
        if (!iconOnly) {
            RECT label = rect;
            label.left += px(35);
            label.right -= px(4);
            putText(dc,controlText(item.hwndItem),label,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS,
                    active ? palette.accentText : palette.ink);
        }
        if (item.itemState&ODS_FOCUS) paintFocus(item.hwndItem,dc,rect,palette,dpi);
        SelectObject(dc,old);
        return;
    }
    fill(dc,rect,palette.back);
    if (item.itemID >= visible.size()) {
        SelectObject(dc,old);
        return;
    }
    auto& row = rows[visible[item.itemID]];
    const auto& id = row.item.stamp.id;
    bool selected = (item.itemState & ODS_SELECTED) != 0;
    bool over = static_cast<int>(item.itemID) == hoverRow;
    rect = cardBounds(rect,dpi);
    rounded(dc,rect,px(14),selected ? palette.selected : over ? palette.hover : palette.paper,
            selected ? palette.accent : palette.border);
    const auto thumb=cardThumbnail(rect,dpi,compact,row.item.image);
    rounded(dc,thumb,px(10),palette.placeholder,palette.placeholder);
    if (row.preview) {
        const auto& preview = *row.preview;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = static_cast<LONG>(preview.width);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(preview.height);
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        const int bw = thumb.right-thumb.left, bh = thumb.bottom-thumb.top;
        const double scale = std::min(double(bw)/preview.width,double(bh)/preview.height);
        const auto w = static_cast<int>(preview.width*scale), h = static_cast<int>(preview.height*scale);
        int clip = SaveDC(dc);
        if (clip) {
            HRGN mask = CreateRoundRectRgn(thumb.left,thumb.top,thumb.right,thumb.bottom,px(10),px(10));
            if (mask) { ExtSelectClipRgn(dc,mask,RGN_AND); DeleteObject(mask); }
        }
        SetStretchBltMode(dc,HALFTONE);
        StretchDIBits(dc,thumb.left+(bw-w)/2,thumb.top+(bh-h)/2,w,h,0,0,
                      static_cast<int>(preview.width),static_cast<int>(preview.height),preview.pixels.data(),
                      &bmi,DIB_RGB_COLORS,SRCCOPY);
        if (clip) RestoreDC(dc,clip);
    } else {
        int size = px(row.item.image ? 26 : 33);
        drawIcon(dc,row.item.image ? Glyph::Image : Glyph::Text,(thumb.left+thumb.right-size)/2,
                 (thumb.top+thumb.bottom-size)/2,size,palette.muted);
    }
    const int textLeft = thumb.right+px(compact?10:13), textRight=rect.right-px(compact?39:73);
    const auto label = row.snippet.empty() ? (row.item.current() ? tr(S::CurrentContents) :
        row.item.image ? tr(S::Image) : tr(row.details ? S::EmptyText : S::Text)) : row.snippet.c_str();
    SelectObject(dc,row.item.image || row.snippet.empty() ? bold : font);
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc,&metrics);
    int lines = compact ? 2 : 3;
    RECT title{textLeft,rect.top+px(compact?7:12),textRight,
        std::min<LONG>(rect.bottom-px(compact?26:31),rect.top+px(compact?7:12)+metrics.tmHeight*lines)};
    putText(dc,label,title,DT_EDITCONTROL|DT_END_ELLIPSIS|DT_WORDBREAK,palette.ink);
    SelectObject(dc,font);
    std::wstring info;
    if (row.item.stamp.time.wYear) {
        auto time = clockLabel(row.item.stamp.time,false);
        std::replace(time.begin(),time.end(),L'-',L':');
        info = (compact ? L"" : clockLabel(row.item.stamp.time,true) + L"  ") + time.substr(0,5);
    } else info = tr(S::LiveClipboard);
    if (row.width) info += L"  ·  " + std::to_wstring(row.width) + L" × " + std::to_wstring(row.height) + L" px";
    RECT meta{textLeft,rect.bottom-px(29),rect.right-px(compact?39:14),rect.bottom-px(8)};
    if (saved.contains(id)) {
        auto withBadge = info + tr(S::SavedBadge);
        SIZE width{};
        GetTextExtentPoint32W(dc,withBadge.c_str(),static_cast<int>(withBadge.size()),&width);
        if (width.cx <= meta.right-meta.left) info = std::move(withBadge);
        else {
            drawIcon(dc,Glyph::Check,meta.right-px(15),meta.top+px(3),px(15),palette.accent);
            meta.right -= px(20);
        }
    }
    putText(dc,info,meta,DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER,palette.muted);
    for (int action : {1,2}) {
        if (action == 1 && row.item.current()) continue;
        auto area = cardAction(rect,dpi,action,compact);
        if (over && hoverAction == action) rounded(dc,area,px(9),palette.pressed,palette.pressed);
        const bool star = favorites.contains(id);
        const auto glyph = action == 2 ? Glyph::Menu : star ? Glyph::Favorite : Glyph::Star;
        drawIcon(dc,glyph,(area.left+area.right-px(17))/2,(area.top+area.bottom-px(17))/2,px(17),
                 action == 1 && star ? palette.accent : palette.muted);
    }
    if (item.itemState & ODS_FOCUS && !selected) {
        InflateRect(&rect,-px(3),-px(3));
        paintFocus(list,dc,rect,palette,dpi);
    }
    SelectObject(dc,old);
}
}
