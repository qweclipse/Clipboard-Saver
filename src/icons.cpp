
#include "app.h"
#include <gdiplus.h>
#include <span>
#include <array>

namespace cs {
namespace {
#include "../resources/icons/glyphs.inc"
struct Renderer {
    ULONG_PTR token{};
    std::array<std::unique_ptr<Gdiplus::GraphicsPath>,std::size(vectors)> paths;
    Renderer() {
        Gdiplus::GdiplusStartupInput start;
        Gdiplus::GdiplusStartup(&token,&start,nullptr);
    }
    ~Renderer() {
        for (auto& p:paths) p.reset();
        if (token) Gdiplus::GdiplusShutdown(token);
    }
    Gdiplus::GraphicsPath* path(size_t index) {
        if (!token) return nullptr;
        if (!paths[index]) {
            using namespace Gdiplus;
            auto path=std::make_unique<GraphicsPath>();
            PointF previous{};
            auto bytes=vectors[index];
            for (size_t i=0;i<bytes.size();) {
                BYTE code=bytes[i++];
                if (code==255) path->CloseFigure();
                else if (code==254) {
                    path->StartFigure();
                    previous={bytes[i]/10.0f,bytes[i+1]/10.0f};
                    i+=2;
                } else {
                    PointF next{code/10.0f,bytes[i++]/10.0f};
                    path->AddLine(previous,next);
                    previous=next;
                }
            }
            paths[index]=std::move(path);
        }
        return paths[index].get();
    }
};
Renderer& renderer() { static Renderer value; return value; }
void paintIcon(Gdiplus::Graphics& g,Glyph glyph,int x,int y,int size,COLORREF value) {
    const size_t logical=static_cast<size_t>(glyph);
    const auto index=logical>static_cast<size_t>(Glyph::Favorite)?logical-1:logical;
    using namespace Gdiplus;
    const auto path=renderer().path(index);
    if (!path) return;
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.TranslateTransform(static_cast<REAL>(x),static_cast<REAL>(y));
    g.ScaleTransform(size/24.0f,size/24.0f);
    const Color shade(255,GetRValue(value),GetGValue(value),GetBValue(value));
    if (glyph==Glyph::Favorite) { SolidBrush brush(shade); g.FillPath(&brush,path); }
    Pen stroke(shade,2);
    stroke.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    stroke.SetLineJoin(LineJoinRound);
    g.DrawPath(&stroke,path);
}
}
void drawIcon(HDC dc,Glyph glyph,int x,int y,int size,COLORREF color) {
    if (!dc || size<=0) return;
    if (!renderer().token) return;
    Gdiplus::Graphics graphics(dc);
    paintIcon(graphics,glyph,x,y,size,color);
}
HBITMAP iconBitmap(Glyph glyph,int size,COLORREF color) {
    if (size<=0 || !renderer().token) return nullptr;
    BITMAPINFO format{};
    format.bmiHeader={sizeof(BITMAPINFOHEADER),size,-size,1,32};
    void* bits{};
    auto handle=CreateDIBSection(nullptr,&format,DIB_RGB_COLORS,&bits,nullptr,0);
    if (!handle) return nullptr;
    Gdiplus::Bitmap bitmap(size,size,size*4,PixelFormat32bppPARGB,static_cast<BYTE*>(bits));
    Gdiplus::Graphics graphics(&bitmap);
    graphics.Clear(Gdiplus::Color(0,0,0,0));
    paintIcon(graphics,glyph,0,0,size,color);
    return handle;
}
}
