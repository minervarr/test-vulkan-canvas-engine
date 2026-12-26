// utf16_math_test -- ties lean/CanvasProofs.lean to app_shell/utf16_utf8.cc and guards the exact-size to_utf8.
//  * every Unicode scalar value (U+0000..U+10FFFF without surrogates) round-trips UTF-16 -> UTF-8 -> UTF-16
//    and the UTF-8 equals an independent encoder written here;
//  * the live to_utf8 equals the version before the change (utf16_ref) on random unit sequences, lone
//    surrogates included, with the cursor offset;
//  * documented behaviour on INVALID input (the decoder does not validate), pinned so a change is noticed.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "utf16_utf8.hh"

namespace utf16_ref {
std::string to_utf8(const uint16_t* u, size_t len, size_t cursorUnits = 0, size_t* cursorByte = nullptr);
std::vector<uint16_t> to_utf16(const std::string& utf8);
}

static uint32_t g = 0x1234ABCDu;
static uint32_t rnd() { g ^= g << 13; g ^= g >> 17; g ^= g << 5; return g; }

static void enc(std::string& o, uint32_t c) {   // independent oracle (RFC 3629)
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | (c >> 18)); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
}

int main() {
    // ---- every scalar value: round trip + independent encoder --------------------------------------
    {
        std::vector<uint16_t> units;
        std::string expect;
        auto flush = [&] {
            const std::string got = utf16::to_utf8(units.data(), units.size());
            assert(got == expect);
            assert(utf16::to_utf16(got) == units);
            units.clear(); expect.clear();
        };
        for (uint32_t c = 0; c <= 0x10FFFF; ++c) {
            if (c >= 0xD800 && c <= 0xDFFF) continue;
            if (c < 0x10000) units.push_back((uint16_t)c);
            else { const uint32_t v = c - 0x10000; units.push_back((uint16_t)(0xD800 + (v >> 10))); units.push_back((uint16_t)(0xDC00 + (v & 0x3FF))); }
            enc(expect, c);
            if (units.size() >= (1u << 20)) flush();
        }
        flush();
    }

    // ---- live == original, valid or not, with the cursor -------------------------------------------
    long compared = 0;
    for (int iter = 0; iter < 20000; ++iter) {
        const size_t len = rnd() % 600;
        std::vector<uint16_t> u(len);
        const int mode = rnd() % 4;
        for (auto& x : u) {
            switch (mode) {
                case 0: x = (uint16_t)(rnd() % 0x80); break;                 // ASCII
                case 1: x = (uint16_t)(0xD800 + rnd() % 0x800); break;       // surrogates only (mostly unpaired)
                case 2: x = (uint16_t)(rnd() % 3 ? 0x4E00 + rnd() % 0x100 : 0xD800 + rnd() % 0x800); break;
                default: x = (uint16_t)rnd(); break;
            }
        }
        const size_t cur = rnd() % (len + 3);
        size_t cbA = 99, cbB = 77;
        const std::string a = utf16::to_utf8(u.data(), len, cur, &cbA);
        const std::string b = utf16_ref::to_utf8(u.data(), len, cur, &cbB);
        assert(a == b && cbA == cbB);
        compared += (long)len;
    }
    {   // null pointer, empty input, cursor out of range
        size_t cb = 5;
        assert(utf16::to_utf8(nullptr, 0, 0, &cb).empty() && cb == 0);
        assert(utf16::to_utf8(nullptr, 7, 3, &cb).empty() && cb == 0);
    }

    // ---- to_utf16 on arbitrary bytes: untouched, but pinned against the original -------------------
    for (int iter = 0; iter < 20000; ++iter) {
        std::string s(rnd() % 300, '\0');
        for (char& c : s) c = (char)rnd();
        assert(utf16::to_utf16(s) == utf16_ref::to_utf16(s));
    }

    // ---- behaviour on invalid input (documented in the audit report) -------------------------------
    {
        const uint16_t lone[1] = {0xD800};
        assert(utf16::to_utf8(lone, 1) == std::string("\xED\xA0\x80"));            // lone surrogate -> 3 bytes, invalid UTF-8
        const auto over = utf16::to_utf16(std::string("\xF7\xBF\xBF\xBF"));         // 4-byte sequence above U+10FFFF
        assert(over.size() == 2 && over[0] == 0xDFBF && over[1] == 0xDFFF);          // not a valid surrogate pair
        assert(utf16::to_utf16(std::string("\xC0\x80")) == std::vector<uint16_t>{0}); // overlong NUL accepted
    }
    std::printf("utf16_math_test: ok (%ld units compared against the original)\n", compared);
    return 0;
}
