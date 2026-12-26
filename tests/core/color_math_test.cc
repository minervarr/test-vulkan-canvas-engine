// color_math_test -- ties lean/CanvasProofs.lean to the real colour and easing code, and measures what the
// Lean model cannot (IEEE-754): the float facts are checked here exhaustively or against long double.
//  * RGB()/GetRValue.. and toBgr8/fromBgr8 on ALL 2^24 colours;
//  * the 8-bit sRGB round trip on all 256 values; the error of srgbToLinear/linearToSrgb against long double;
//  * lerp(a, b, 0) == a exactly, lerp(a, b, 1) == b is NOT guaranteed (counted, not asserted);
//  * easeInOutCubic: endpoints, centre, monotone, symmetric to float precision.
// quantize8(NaN) converts NaN to uint32_t, which is undefined in C++; this test never calls it with NaN.
#undef NDEBUG
#include "vce_color.hh"
#include "color.hh"
#include "animated_float.hh"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

// The pre-lookup-table conversions (verbatim from vce_color.hh before the change): the oracle.
static Color refFromBgr8(uint32_t v) {
  return {(v & 0xFFu) / 255.0f, ((v >> 8) & 0xFFu) / 255.0f, ((v >> 16) & 0xFFu) / 255.0f, 1.0f};
}
static Color refFromRgba8(uint32_t c) {
  return {((c >> 24) & 0xFFu) / 255.0f, ((c >> 16) & 0xFFu) / 255.0f, ((c >> 8) & 0xFFu) / 255.0f, (c & 0xFFu) / 255.0f};
}
static bool bitsEqual(Color a, Color b) { return std::memcmp(&a, &b, sizeof a) == 0; }

static float nextf(float x) { return std::nextafterf(x, INFINITY); }
static double ulps(float got, long double want) {
    if (want == 0.0L) return std::fabs((double)got) > 0 ? 1e9 : 0.0;
    const float w = (float)want;
    const float u = std::nextafterf(w, INFINITY) - w;
    return (double)std::fabsl(((long double)got - want) / (long double)u);
}

int main() {
    // ---- packing, all 2^24 colours ------------------------------------------------------------------
    for (uint32_t v = 0; v < (1u << 24); ++v) {
        const uint8_t r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF;
        const ColorRef c = RGB(r, g, b);
        assert(c == v && (c >> 24) == 0);
        assert(GetRValue(c) == r && GetGValue(c) == g && GetBValue(c) == b);
        assert(toBgr8(fromBgr8(v)) == v);          // float round trip of every 8-bit colour
        assert(bitsEqual(fromBgr8(v), refFromBgr8(v)));            // the lookup table returns the division's bits
        assert(bitsEqual(fromRgba8(v << 8 | (v & 0xFF)), refFromRgba8(v << 8 | (v & 0xFF))));
    }

    for (uint32_t v : {0x00000000u, 0xFFFFFFFFu, 0x80808080u, 0x01020304u, 0xFE00FF01u, 0x7F7F7F7Fu})
        assert(bitsEqual(fromRgba8(v), refFromRgba8(v)));
    static_assert(fromBgr8(0x00FF8000u).r == 0.0f && fromBgr8(0x00FF8000u).b == 1.0f, "still constexpr");

    // ---- quantize8: monotone, clamped ---------------------------------------------------------------
    {
        uint32_t prev = 0;
        for (int i = -100000; i <= 1100000; ++i) {
            const uint32_t q = quantize8(i / 1000000.0f);
            assert(q >= prev && q <= 255);
            prev = q;
        }
        assert(quantize8(-5.0f) == 0 && quantize8(5.0f) == 255 && quantize8(0.5f) == 128);
        assert(quantize8(INFINITY) == 255 && quantize8(-INFINITY) == 0);
    }

    // ---- sRGB transfer functions --------------------------------------------------------------------
    for (int v = 0; v < 256; ++v) {
        const float x = v / 255.0f;
        assert(quantize8(linearToSrgb(srgbToLinear(x))) == (uint32_t)v);   // lossless for every 8-bit value
    }
    double worstFwd = 0, worstInv = 0;
    for (uint32_t bits = 0; bits <= 0x3F800000u; bits += 13) {            // every 13th float in [0, 1]
        float x; std::memcpy(&x, &bits, 4);
        long double lin = x <= 0.04045L ? x / 12.92L : powl((x + 0.055L) / 1.055L, 2.4L);
        long double srgb = x <= 0.0031308L ? x * 12.92L : 1.055L * powl(x, 1.0L / 2.4L) - 0.055L;
        worstFwd = std::fmax(worstFwd, ulps(srgbToLinear(x), lin));
        worstInv = std::fmax(worstInv, ulps(linearToSrgb(x), srgb));
    }
    std::printf("sRGB error vs long double: srgbToLinear <= %.2f ulp, linearToSrgb <= %.2f ulp\n", worstFwd, worstInv);
    assert(worstFwd <= 8.0 && worstInv <= 8.0);

    // ---- lerp ----------------------------------------------------------------------------------------
    int notB = 0;
    for (int i = 0; i < 256; ++i) {
        for (int j = 0; j < 256; ++j) {
            const Color a{i / 255.0f, 0, 0, 1}, b{j / 255.0f, 0, 0, 1};
            assert(lerp(a, b, 0.0f).r == a.r);
            if (lerp(a, b, 1.0f).r != b.r) ++notB;
        }
    }
    std::printf("lerp(a, b, 1) != b for %d of 65536 pairs of 8-bit values\n", notB);

    // ---- easeInOutCubic ------------------------------------------------------------------------------
    assert(easeInOutCubic(0.0f) == 0.0f && easeInOutCubic(1.0f) == 1.0f && easeInOutCubic(0.5f) == 0.5f);
    float prevE = 0;
    double worstSym = 0;
    for (uint32_t bits = 0; bits <= 0x3F800000u; bits += 16) {
        float t; std::memcpy(&t, &bits, 4);
        const float e = easeInOutCubic(t);
        assert(e >= prevE && e >= 0.0f && e <= 1.0f);
        prevE = e;
        worstSym = std::fmax(worstSym, std::fabs((double)easeInOutCubic(1.0f - t) - (1.0 - (double)e)));
    }
    std::printf("easeInOutCubic: monotone on 66M samples, symmetry error <= %.3g\n", worstSym);
    assert(worstSym <= 2e-7);
    (void)nextf;
    std::puts("color_math_test: ok");
    return 0;
}
