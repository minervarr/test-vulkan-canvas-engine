// color_bench -- not a ctest. fromBgr8 / fromRgba8: lookup table (live) against the division (verbatim original).
#include "vce_color.hh"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>
static Color refFromBgr8(uint32_t v) { return {(v & 0xFFu) / 255.0f, ((v >> 8) & 0xFFu) / 255.0f, ((v >> 16) & 0xFFu) / 255.0f, 1.0f}; }
static Color refFromRgba8(uint32_t c) { return {((c >> 24) & 0xFFu) / 255.0f, ((c >> 16) & 0xFFu) / 255.0f, ((c >> 8) & 0xFFu) / 255.0f, (c & 0xFFu) / 255.0f}; }
template <class F> static double best_ns(F f, size_t n) {
    double best = 1e30;
    for (int r = 0; r < 9; ++r) {
        auto t0 = std::chrono::steady_clock::now();
        float s = 0;
        for (int k = 0; k < 4; ++k) s += f();
        auto t1 = std::chrono::steady_clock::now();
        asm volatile("" ::"r"(s));
        best = std::min(best, std::chrono::duration<double>(t1 - t0).count());
    }
    return best * 1e9 / (4.0 * n);
}
int main() {
    std::vector<uint32_t> in(1u << 20);
    uint32_t x = 5; for (auto& v : in) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; v = x; }
    const size_t n = in.size();
    auto sumB = [&](auto fn) { return [&, fn] { float s = 0; for (uint32_t v : in) { Color c = fn(v); s += c.r + c.g + c.b; } return s; }; };
    const double a = best_ns(sumB(refFromBgr8), n), b = best_ns(sumB(fromBgr8), n);
    const double c = best_ns(sumB(refFromRgba8), n), d = best_ns(sumB(fromRgba8), n);
    std::printf("fromBgr8   original %5.2f ns   table %5.2f ns   x%.2f\n", a, b, a / b);
    std::printf("fromRgba8  original %5.2f ns   table %5.2f ns   x%.2f\n", c, d, c / d);
}
