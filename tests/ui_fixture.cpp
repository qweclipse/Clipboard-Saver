#include "app.h"
#include <array>
#include <cstring>

namespace cs {
bool fixtureDwm() {
    static const bool enabled=[] {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"CS_FIXTURE_DWM",value,2)==1 && value[0]==L'1';
    }();
    return enabled;
}
Payload fixtureImage(unsigned width, unsigned height, unsigned variant, const CancelWork& cancel) {
    Payload image;
    image.kind = Kind::Image;
    image.dib = true;
    BITMAPV5HEADER header{};
    header.bV5Size = sizeof header;
    header.bV5Width = static_cast<LONG>(width);
    header.bV5Height = -static_cast<LONG>(height);
    header.bV5Planes = 1;
    header.bV5BitCount = 32;
    header.bV5Compression = BI_BITFIELDS;
    header.bV5RedMask = 0x00ff0000;
    header.bV5GreenMask = 0x0000ff00;
    header.bV5BlueMask = 0x000000ff;
    header.bV5AlphaMask = 0xff000000;
    header.bV5CSType = LCS_sRGB;
    image.image.resize(sizeof header + size_t(width) * height * 4);
    memcpy(image.image.data(), &header, sizeof header);
    for (unsigned y = 0; y < height; ++y) {
        if (cancel && y % 32 == 0 && cancel()) throw Error(tr(S::PreviewInterrupted));
        const int py=static_cast<int>(y*260/height);
        auto pixel = image.image.data() + sizeof header + size_t(y)*width*4;
        for (unsigned x = 0; x < width; ++x,pixel+=4) {
            const int px=static_cast<int>(x*416/width);
            const int peak = 102 + abs(px-225)%53 + abs(px-250)/5;
            const bool rock = py >= peak && py < 187;
            if (variant == 0) {
                const int ribbon = abs(py - 138 + (px-154)*(px-154)/1000);
                pixel[0] = static_cast<BYTE>(220 - ribbon/4);
                pixel[1] = static_cast<BYTE>(90 + 3*py/10 - ribbon/2);
                pixel[2] = static_cast<BYTE>(26 + (px+py)/14);
            } else {
                pixel[0] = static_cast<BYTE>(rock ? 114 + py/5 : 182 + (py%45)/2);
                pixel[1] = static_cast<BYTE>(rock ? 112 + py/6 : 118 + py/5);
                pixel[2] = static_cast<BYTE>(rock ? 89 + py/5 : 52 + py/3);
            }
            pixel[3] = variant==2 ? static_cast<BYTE>(px*255/416) : 255;
        }
    }
    return image;
}
std::vector<Row> fixtureRows() {
    std::vector<Row> rows;
    auto add=[&]() -> Row& {
        auto& row=rows.emplace_back();
        const size_t i=rows.size()-1;
        row.item.stamp={{2026,11,0,29,16,static_cast<WORD>(59-i),0,0},L"fixture-"+std::to_wstring(i)};
        return row;
    };
    auto picture=[&](unsigned w,unsigned h,unsigned variant) {
        auto& row=add();
        row.item.image=true;
        row.item.fixtureWidth=w; row.item.fixtureHeight=h; row.item.fixtureStyle=variant;
        row.width=w; row.height=h;
    };
    auto note=[&](std::wstring_view text,size_t repeats=1) {
        auto& row=add();
        row.item.text=true;
        row.item.fixture=std::make_shared<Payload>();
        row.item.fixture->text.reserve(text.size()*repeats);
        for (size_t i=0;i<repeats;++i) row.item.fixture->text+=text;
    };
    picture(960,540,0);
    note(L"Нужно отправить отчёт до пятницы.\r\nСогласовать окончательную версию.\r\n\r\n"
         L"Review notes / next steps\r\nȘosea, țară, заметки, 😀\r\n");
    picture(540,840,2);
    note(L"Синтетическая длинная заметка · Long synthetic note · Țară · 😀\r\n",6200);
    for (unsigned i=0;i<24;++i) note(L"Meeting notes / todo\r\nUpdate the checklist before the next review.");
    picture(3840,2160,1);
    picture(7680,4320,0);
    return rows;
}
}
