
#pragma once
#include <cstdint>

namespace cs {
struct PixelScroll {
    int position{}, target{}, origin{}, limit{}, remainder{};
    uint64_t started{};
    bool running{};
    void bounds(int maximum);
    void jump(int pixels);
    void wheel(int delta, int distance, uint64_t now, bool animate, unsigned duration);
    bool advance(uint64_t now, unsigned duration);
};
}
