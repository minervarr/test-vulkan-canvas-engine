// utf16_bench -- not a ctest. Throughput of the exact-size to_utf8 against the original (utf16_ref).
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "utf16_utf8.hh"
namespace utf16_ref { std::string to_utf8(const uint16_t* u, size_t len, size_t cursorUnits = 0, size_t* cursorByte = nullptr); }

template <class F> static double best_mb_s(F f, size_t unitBytes) {
    double best = 1e30;
    for (int r = 0; r < 9; ++r) {
        auto t0 = std::chrono::steady_clock::now();
        size_t sink = 0;
        for (int i = 0; i < 16; ++i) sink += f().size();
        auto t1 = std::chrono::steady_clock::now();
        asm volatile("" ::"r"(sink));
        best = std::min(best, std::chrono::duration<double>(t1 - t0).count());
    }
    return (double)unitBytes * 16 / best / 1e6;
}
int main() {
    const size_t n = 1u << 20;
    struct { const char* name; int kind; } mixes[] = {{"Latin (ASCII)", 0}, {"CJK (3-byte)", 1}, {"mixed with emoji", 2}};
    for (auto& m : mixes) {
        std::vector<uint16_t> u;
        uint32_t x = 99;
        while (u.size() < n) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            if (m.kind == 0) u.push_back(0x20 + x % 90);
            else if (m.kind == 1) u.push_back(0x4E00 + x % 0x4000);
            else if (x % 10 == 0) { u.push_back(0xD83D); u.push_back(0xDE00 + x % 0x40); }
            else if (x % 3 == 0) u.push_back(0x4E00 + x % 0x400);
            else u.push_back(0x20 + x % 90);
        }
        const double a = best_mb_s([&] { return utf16_ref::to_utf8(u.data(), u.size()); }, u.size() * 2);
        const double b = best_mb_s([&] { return utf16::to_utf8(u.data(), u.size()); }, u.size() * 2);
        std::printf("%-18s original %8.1f MB/s (UTF-16 in)   optimised %8.1f MB/s   x%.2f\n", m.name, a, b, b / a);
    }
}
