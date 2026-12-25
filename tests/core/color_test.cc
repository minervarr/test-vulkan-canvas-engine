// vce_color: transfer-function round trips, premultiply, output policy, the
// palette aliases and the 8-bit packing. CPU only.
#undef NDEBUG
#include "vce_color.hh"
#include "types.hh"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>

static bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
static bool same(Color a, Color b, float eps = 1e-5f) {
  return near(a.r, b.r, eps) && near(a.g, b.g, eps) && near(a.b, b.b, eps) && near(a.a, b.a, eps);
}

int main() {
  // Anchors of the sRGB curve.
  assert(near(srgbToLinear(0.0f), 0.0f));
  assert(near(srgbToLinear(1.0f), 1.0f));
  assert(near(srgbToLinear(0.5f), 0.21404114f, 1e-5f));
  assert(near(linearToSrgb(0.5f), 0.7353569f, 1e-5f));
  assert(near(srgbToLinear(0.04f), 0.04f / 12.92f));  // linear toe

  // Round trip over the whole range, both directions.
  for (int i = 0; i <= 1000; ++i) {
    const float v = i / 1000.0f;
    assert(near(linearToSrgb(srgbToLinear(v)), v, 2e-6f));
    assert(near(srgbToLinear(linearToSrgb(v)), v, 2e-6f));
  }
  // Extended range (scRGB) is mirrored and survives the round trip.
  assert(near(linearToSrgb(srgbToLinear(1.5f)), 1.5f, 1e-4f));
  assert(near(srgbToLinear(-0.25f), -srgbToLinear(0.25f)));

  // Colour helpers keep alpha out of the transfer function.
  const Color c{0.2f, 0.4f, 0.8f, 0.3f};
  assert(same(toSrgb(toLinear(c)), c, 1e-5f));
  assert(near(toLinear(c).a, 0.3f));

  // Premultiply.
  const Color p = premultiply(c);
  assert(near(p.r, 0.06f) && near(p.g, 0.12f) && near(p.b, 0.24f) && near(p.a, 0.3f));
  assert(same(unpremultiply(p), c, 1e-6f));
  assert(same(unpremultiply({0.5f, 0.5f, 0.5f, 0.0f}), {0, 0, 0, 0}));
  assert(same(premultiply({0.2f, 0.4f, 0.8f, 1.0f}), {0.2f, 0.4f, 0.8f, 1.0f}));

  // lerp / withAlpha.
  assert(same(lerp({0, 0, 0, 0}, {1, 1, 1, 1}, 0.25f), {0.25f, 0.25f, 0.25f, 0.25f}));
  assert(withAlpha(c, 1.0f).a == 1.0f && withAlpha(c, 1.0f).r == c.r);

  // Output policy: SDR leaves authored colours alone, scRGB/PQ linearise.
  assert(same(authoredToOutput(c, OutputEncode::Srgb), c));
  assert(same(authoredToOutput(c, OutputEncode::LinearScRgb), toLinear(c)));
  assert(same(authoredToOutput(c, OutputEncode::PQ), toLinear(c)));
  assert(static_cast<int>(OutputEncode::Srgb) == 0 && static_cast<int>(OutputEncode::LinearScRgb) == 1 &&
         static_cast<int>(OutputEncode::PQ) == 2);  // shader specialization values

  // 8-bit packing: RGBA, and the COLORREF-style BGR used by app_shell.
  static_assert(toBgr8({1.0f, 0.0f, 0.0f, 1.0f}) == 0x0000FFu, "red is the low byte");
  static_assert(toBgr8({0.0f, 0.0f, 1.0f, 1.0f}) == 0xFF0000u, "blue is the high byte");
  assert(toRgba8(fromRgba8(0x12345678u)) == 0x12345678u);
  assert(fromBgr8(toBgr8(c)).r == fromBgr8(toBgr8(c)).r);
  for (uint32_t v : {0x000000u, 0xFFFFFFu, 0x336699u, 0xABCDEFu}) assert(toBgr8(fromBgr8(v)) == v);
  assert(quantize8(-1.0f) == 0 && quantize8(2.0f) == 255 && quantize8(0.5f) == 128);

  // One palette: col:: (via canvas.hh's alias) and ui::Colors defaults agree
  // with palette:: -- checked in the ui/draw tests that link them; here pin the
  // values the old col:: constants had.
  static_assert(palette::accent.r == 0.30f && palette::accent.g == 0.55f &&
                palette::accent.b == 0.95f && palette::accent.a == 1.0f);
  static_assert(palette::panel2.r == 0.15f && palette::text.r == 0.96f);

  // Value types stay what the records expect.
  static_assert(sizeof(Color) == 16 && sizeof(Rect) == 16);

  std::puts("color_test: ok");
  return 0;
}
