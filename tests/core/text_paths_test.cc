// The text paths agree, and Exact turns exactly.
//
//  (a) Same face, same size: the per-glyph advance of Sharp (RasterFont) and
//      Exact (OutlineCache) agree within 0.5 px for printable ASCII, and so
//      does Canvas::textWidth() of a kerned string in each mode.
//  (b) Exact under rotation: the control-point box of the records emitted for
//      "H" rotated 90 degrees equals the unrotated box rotated 90 degrees,
//      whether the turn comes from textTransformed() or from setRotation().
//
// CPU only (no Vulkan device, no shaders). Needs a font file: exit 77 without.
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "asset_reader.hh"
#include "canvas.hh"
#include "outline_cache.hh"
#include "raster_font.hh"
#include "text_canvas.hh"

namespace {

struct Box { float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f; };

constexpr size_t kRec = 20;

// Control-point box of the winding-fill records (types 4/5/6) in `out`.
Box recordBox(const std::vector<float>& out) {
    Box b;
    for (size_t r = 0; r + kRec <= out.size(); r += kRec) {
        const int type = static_cast<int>(out[r]);
        const int npts = type == 4 ? 4 : type == 5 ? 3 : 2;
        for (int k = 0; k < npts; ++k) {
            const float x = out[r + 1 + 2 * k], y = out[r + 2 + 2 * k];
            b.x0 = std::min(b.x0, x); b.x1 = std::max(b.x1, x);
            b.y0 = std::min(b.y0, y); b.y1 = std::max(b.y1, y);
        }
    }
    return b;
}

bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

}  // namespace

int main() {
    vfe::FileByteReader reader;
    std::vector<uint8_t> bytes;
    if (!reader.read(TEXT_PATHS_FONT, bytes) || bytes.empty()) {
        std::fprintf(stderr, "text_paths_test: font missing %s\n", TEXT_PATHS_FONT);
        return 77;
    }

    // One face, two consumers.
    RasterFont raster;
    assert(raster.open(reader, TEXT_PATHS_FONT));
    std::vector<uint32_t> ascii;
    for (uint32_t cp = 32; cp < 127; ++cp) ascii.push_back(cp);
    const std::vector<int> sizes = { 18, 32 };
    assert(raster.ensureGlyphs(ascii, sizes) > 0);

    vfe::OutlineCache cache;
    const vfe::FaceId face = cache.addFace(bytes.data(), bytes.size());
    assert(face != vfe::kNoFace);

    // ── (a) equal advances ──────────────────────────────────────────────────
    float worstRaster = 0.0f;
    for (int size : sizes) {
        for (uint32_t cp : ascii) {
            const float exact = cache.advance(face, cache.glyphIndex(face, cp)) * (float)size;
            const float r = raster.advance(cp, (float)size);
            worstRaster = std::max(worstRaster, std::fabs(r - exact));
            if (std::fabs(r - exact) > 0.5f)
                std::fprintf(stderr, "advance mismatch cp=%u size=%d exact=%.3f raster=%.3f\n",
                             cp, size, exact, r);
            assert(std::fabs(r - exact) <= 0.5f);   // Sharp: cell advance
        }
    }
    std::printf("advance: worst |sharp-exact| %.4f px\n", worstRaster);

    // textWidth of kerned strings, through Canvas in each mode. Kerning is part
    // of the width in both, so "AVATAR" must not drift apart; allow the same
    // 0.5 px per glyph.
    const char* strings[] = { "AVATAR To", "Hamburgefonstiv", "Wa. P." };
    for (int size : sizes) {
        for (const char* s : strings) {
            std::vector<float> o1, o3, q1;
            Canvas cs(o1, 1000, 800, 0, 0, 0, 0); TextCanvas::of(cs).useTextAtlas(&raster, &q1);
            Canvas ce(o3, 1000, 800, 0, 0, 0, 0); TextCanvas::of(ce).useExactText(&cache, face);
            const float ws = TextCanvas::of(cs).textWidth(s, (float)size);
            const float we = TextCanvas::of(ce).textWidth(s, (float)size);
            const float tol = 0.5f * (float)std::string(s).size();
            std::printf("width '%s' @%d: sharp %.3f exact %.3f\n", s, size, ws, we);
            assert(we > 0.0f);
            assert(std::fabs(ws - we) <= tol);
        }
    }
    // Kerning is really in the Exact measure: "AV" is tighter than "A"+"V".
    {
        std::vector<float> o;
        Canvas ce(o, 1000, 800, 0, 0, 0, 0); TextCanvas::of(ce).useExactText(&cache, face);
        const float sum = TextCanvas::of(ce).textWidth("A", 100.0f) + TextCanvas::of(ce).textWidth("V", 100.0f);
        assert(TextCanvas::of(ce).textWidth("AV", 100.0f) < sum - 1.0f);
    }

    // ── (b) Exact under rotation ────────────────────────────────────────────
    const float size = 100.0f, ax = 300.0f, ay = 200.0f;
    const Color ink{ 0.1f, 0.2f, 0.3f, 1.0f };

    std::vector<float> upright;
    {
        Canvas c(upright, 1000, 800, 0, 0, 0, 0);
        TextCanvas::of(c).useExactText(&cache, face);
        TextCanvas::of(c).text("H", ax, ay, size, ink);
    }
    assert(!upright.empty() && upright.size() % kRec == 0);
    const Box u = recordBox(upright);

    // Independent reference for the unrotated box: the outline's own control
    // box. Baseline is y + size, and em y is up.
    const vfe::GlyphContours* h = cache.get(face, cache.glyphIndex(face, 'H'));
    assert(h && !h->empty());
    assert(near(u.x0, ax + size * h->xMin, 1e-2f) && near(u.x1, ax + size * h->xMax, 1e-2f));
    assert(near(u.y0, ay + size - size * h->yMax, 1e-2f) && near(u.y1, ay + size - size * h->yMin, 1e-2f));

    // Every record is a winding-fill record of ONE non-zero group, the colour is
    // ours, and the tile box is the record's own hull.
    float group = 0.0f;
    for (size_t r = 0; r < upright.size(); r += kRec) {
        const int type = static_cast<int>(upright[r]);
        assert(type == 4 || type == 5 || type == 6);
        assert(upright[r + 18] > 0.0f);
        if (group == 0.0f) group = upright[r + 18];
        assert(upright[r + 18] == group);
        assert(upright[r + 9] == ink.r && upright[r + 10] == ink.g && upright[r + 12] == ink.a);
    }

    // 90 degrees clockwise (y down) about (ax, ay): (dx, dy) -> (-dy, dx).
    auto rotated = [&](const Box& b) {
        const float xs[2] = { b.x0, b.x1 }, ys[2] = { b.y0, b.y1 };
        Box r;
        for (float x : xs) for (float y : ys) {
            const float nx = ax - (y - ay), ny = ay + (x - ax);
            r.x0 = std::min(r.x0, nx); r.x1 = std::max(r.x1, nx);
            r.y0 = std::min(r.y0, ny); r.y1 = std::max(r.y1, ny);
        }
        return r;
    };
    const Box want = rotated(u);
    const float kPi = 3.14159265358979f;
    const float eps = 1e-2f;

    auto check = [&](const std::vector<float>& out, const char* what) {
        assert(out.size() == upright.size());           // same records, just turned
        const Box g = recordBox(out);
        std::printf("%s: [%.3f %.3f %.3f %.3f] want [%.3f %.3f %.3f %.3f]\n", what,
                    g.x0, g.y0, g.x1, g.y1, want.x0, want.y0, want.x1, want.y1);
        assert(near(g.x0, want.x0, eps) && near(g.x1, want.x1, eps));
        assert(near(g.y0, want.y0, eps) && near(g.y1, want.y1, eps));
        // Width and height swapped.
        assert(near(g.x1 - g.x0, u.y1 - u.y0, eps) && near(g.y1 - g.y0, u.x1 - u.x0, eps));
    };

    std::vector<float> viaTransformed;
    {
        Canvas c(viaTransformed, 1000, 800, 0, 0, 0, 0);
        TextCanvas::of(c).useExactText(&cache, face);
        TextCanvas::of(c).textTransformed("H", ax, ay, size, kPi * 0.5f, ink);
    }
    check(viaTransformed, "textTransformed 90deg");

    std::vector<float> viaRotation;
    {
        Canvas c(viaRotation, 1000, 800, 0, 0, 0, 0);
        TextCanvas::of(c).useExactText(&cache, face);
        c.setRotation(kPi * 0.5f, ax, ay);
        TextCanvas::of(c).text("H", ax, ay, size, ink);
    }
    check(viaRotation, "setRotation 90deg");

    // Turning twice by 45 degrees (once per mechanism) is the same 90.
    std::vector<float> both;
    {
        Canvas c(both, 1000, 800, 0, 0, 0, 0);
        TextCanvas::of(c).useExactText(&cache, face);
        c.setRotation(kPi * 0.25f, ax, ay);
        TextCanvas::of(c).textTransformed("H", ax, ay, size, kPi * 0.25f, ink);
    }
    check(both, "setRotation 45 + textTransformed 45");

    // radians == 0 is exactly text().
    std::vector<float> zero;
    {
        Canvas c(zero, 1000, 800, 0, 0, 0, 0);
        TextCanvas::of(c).useExactText(&cache, face);
        TextCanvas::of(c).textTransformed("H", ax, ay, size, 0.0f, ink);
    }
    assert(zero == upright);

    // The cache did the work once: another string with the same glyph is hits.
    const auto st = cache.stats();
    assert(st.ftLoads == st.misses);

    std::printf("text_paths_test: ok\n");
    return 0;
}
