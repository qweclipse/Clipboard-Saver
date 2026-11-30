
#pragma once
#include "core.h"
#include <functional>

namespace cs {
class Viewer {
    static LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
    LRESULT dispatch(UINT,WPARAM,LPARAM);
    void paint(HDC);
    void layout();
    void updateFont();
    void syncTextScroll();
    int toolbarHeight() const;
    void pointer(HWND,UINT);
    static LRESULT CALLBACK childProcedure(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    HWND window{},textControl{},textBar{};
    HFONT font{};
    HBRUSH field{};
    HBITMAP imageBits{};
    int textWheel{},lineHeight=16;
    UINT dpi=96;
    bool floating=false, isImage=false, dragging=false, improved=false, limited=false, loading=true, manualZoom=false;
    int theme{};
    POINT down{}, pan{}, before{};
    double zoom=1;
    std::optional<Preview> bitmap;
    std::wstring caption;
    std::function<void()> close, inside, outside, requestQuality;
public:
    Viewer() = default;
    ~Viewer();
    Viewer(const Viewer&)=delete;
    bool open(HWND owner,const RECT& anchor,bool hover,Kind kind,const Settings& settings,
              std::function<void()> closeWindow,std::function<void()> pointerInside,std::function<void()> pointerOutside,
              std::function<void()> quality);
    void display(std::optional<Preview> image,std::wstring_view text,bool clipped);
    void error(const wchar_t* message=nullptr);
    bool contains(HWND other) const { return window && (other == window || IsChild(window,other)); }
    bool hasPoint(POINT point) const;
    bool alive() const { return window != nullptr; }
    bool isHover() const { return floating; }
#ifdef CS_UI_FIXTURE
    unsigned fixtureReady() const { return loading ? 0 : bitmap ? bitmap->sourceWidth : 1; }
#endif
    HWND handle() const { return window; }
    RECT dimensions() const;
};
}
