// Headless GPU check of the 16-bit coverage atlas (R16_UNORM, RasterFont::setCoverage16).
// The same text is drawn through an 8-bit atlas and then a 16-bit one in the SAME renderer, so the
// atlas-format change is exercised too. The two frames must agree to within what coverage quantization
// explains (a few sRGB levels at the faintest edge pixels), must not be identical (or the 16-bit data never
// reached the sampler), and must not differ wildly anywhere (a mis-sized upload reads garbage).
// Exit 77 when the machine cannot run it.
#undef NDEBUG
#include "asset_io.hh"
#include "font_assets.hh"
#include "canvas.hh"
#include "headless.hh"
#include "x11_probe_surface.hh"
#include "raster_font.hh"
#include "renderer.hh"
#include "text_atlas.hh"
#include "text_canvas.hh"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef TEXT_R16_ASSET_ROOT
#define TEXT_R16_ASSET_ROOT ""
#endif
#ifndef TEXT_R16_FONT
#define TEXT_R16_FONT ""
#endif

namespace {

struct RootReader : AssetReader {
    std::string root;
    bool read(const char* path, std::vector<uint8_t>& out) override {
        std::string full = path;
        if (path[0] != '/') full = root + path;
        FILE* f = std::fopen(full.c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        long n = std::ftell(f);
        if (n < 0) { std::fclose(f); return false; }
        std::fseek(f, 0, SEEK_SET);
        out.resize(static_cast<size_t>(n));
        size_t got = std::fread(out.data(), 1, out.size(), f);
        std::fclose(f);
        return got == out.size();
    }
};

struct Rgb { int r, g, b; };

int near(Rgb a, Rgb b, int tol) {
    return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol
        && std::abs(a.b - b.b) <= tol;
}

struct Frame {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    bool bgra = false;
    Rgb at(uint32_t x, uint32_t y) const {
        const uint8_t* p = rgba.data() + (size_t)(y * w + x) * 4;
        if (bgra) return { p[2], p[1], p[0] };
        return { p[0], p[1], p[2] };
    }
};

void layoutText(Renderer& renderer, RasterFont& font, Color page, Color ink,
                std::vector<float>& curves, std::vector<float>& quads,
                std::vector<float>& shapes) {
    Canvas canvas(curves, renderer.width(), renderer.height(), 0, 0, 0, 0);
    canvas.useShapes(&shapes);
    TextCanvas::of(canvas).useTextAtlas(&font, &quads);
    canvas.rect(0, 0, (float)renderer.width(), (float)renderer.height(), page);
    TextCanvas::of(canvas).text("Ag", 24.0f, 28.0f, 64.0f, ink);
}

bool drawText(Renderer& renderer, RasterFont& font, Color page, Color ink,
              Frame& frame) {
    // Layout once so a missing phase is baked before the frame that is read
    // back. Drawing the incomplete frame would be the image readback returns.
    {
        std::vector<float> curves, quads, shapes;
        layoutText(renderer, font, page, ink, curves, quads, shapes);
    }
    if (font.hasMisses() && font.bakeMisses() > 0)
        vce::uploadTextAtlas(renderer, font);
    std::vector<float> curves, quads, shapes;
    layoutText(renderer, font, page, ink, curves, quads, shapes);
    renderer.draw(curves, 0, {}, {}, quads, shapes);
    if (!renderer.readbackLastFrame(frame.rgba, frame.w, frame.h)) return false;
    // The page is not grey. Whichever channel sits nearer the page's red
    // than its blue is R, which tells RGBA from BGRA without asking the
    // swapchain format.
    Rgb raw0;
    const uint8_t* p = frame.rgba.data() + (size_t)(8 * frame.w + 8) * 4;
    raw0 = { p[0], p[1], p[2] };
    const int pageR = (int)std::lround(page.r * 255.0f);
    const int pageB = (int)std::lround(page.b * 255.0f);
    frame.bgra = std::abs(raw0.r - pageB) + std::abs(raw0.b - pageR)
               < std::abs(raw0.r - pageR) + std::abs(raw0.b - pageB);
    return true;
}

}  // namespace

int main() {
    const bool headless = headless_surface_supported();
    if (!headless && !x11_probe_available()) {
        std::fprintf(stderr, "text_r16_probe: neither a headless surface nor an X11 display\n");
        return 77;
    }
    if (!headless) std::fprintf(stderr, "text_r16_probe: no VK_EXT_headless_surface here, using an unmapped X11 window\n");
    RootReader assets;
    assets.root = TEXT_R16_ASSET_ROOT;
    {
        std::vector<uint8_t> spv, fontBytes;
        if (!assets.read("shaders/text_frag.spv", spv) || spv.empty() || !assets.read("shaders/shape_frag.spv", spv)) {
            std::fprintf(stderr, "text_r16_probe: shaders missing under %s\n", assets.root.c_str());
            return 77;
        }
        if (!assets.read(TEXT_R16_FONT, fontBytes) || fontBytes.empty()) {
            std::fprintf(stderr, "text_r16_probe: font missing %s\n", TEXT_R16_FONT);
            return 77;
        }
    }
    const Color paper{ 245 / 255.0f, 245 / 255.0f, 240 / 255.0f, 1.0f };
    const Color pink { 217 / 255.0f,  64 / 255.0f, 115 / 255.0f, 1.0f };
    const Color navy {  32 / 255.0f,  35 / 255.0f,  48 / 255.0f, 1.0f };
    const Color rose { 255 / 255.0f, 240 / 255.0f, 245 / 255.0f, 1.0f };
    try {
        std::unique_ptr<SurfaceProvider> surfaceOwner;
        if (headless) surfaceOwner = std::make_unique<HeadlessSurfaceProvider>(320, 160);
        else surfaceOwner = std::make_unique<X11ProbeSurface>(320, 160);
        SurfaceProvider& surface = *surfaceOwner;
        Renderer renderer(surface, assets, 3);
        renderer.setPresentEnabled(false);
        VfeAssets fontAssets(assets);
        Frame f8[2], f16[2];
        for (int bits = 8; bits <= 16; bits += 8) {
            RasterFont font;
            if (!font.open(fontAssets, TEXT_R16_FONT)) { std::fprintf(stderr, "text_r16_probe: font open failed\n"); return 77; }
            if (bits == 16 && !font.setCoverage16(true)) { std::fprintf(stderr, "text_r16_probe: setCoverage16 refused\n"); return 1; }
            if (font.atlasChannels() != (bits == 16 ? 2u : 1u)) { std::fprintf(stderr, "text_r16_probe: wrong atlasChannels\n"); return 1; }
            if (font.ensureGlyphs({ 'A', 'g' }, { 64 }) < 0) { std::fprintf(stderr, "text_r16_probe: bake failed\n"); return 1; }
            vce::uploadTextAtlas(renderer, font);
            if (!vce::textAtlasReady(renderer)) { std::fprintf(stderr, "text_r16_probe: text pipeline missing (%d-bit)\n", bits); return 1; }
            Frame* out = bits == 8 ? f8 : f16;
            if (!drawText(renderer, font, paper, pink, out[0]) || !drawText(renderer, font, navy, rose, out[1])) {
                std::fprintf(stderr, "text_r16_probe: readback failed\n"); return 1;
            }
        }
        int worst = 0, differing = 0, big = 0, inkSame = 0, ink = 0;
        double sum = 0; uint64_t n = 0;
        for (int k = 0; k < 2; ++k) {
            if (f8[k].w != f16[k].w || f8[k].h != f16[k].h) { std::fprintf(stderr, "text_r16_probe: frame size differs\n"); return 1; }
            f16[k].bgra = f8[k].bgra;
            for (uint32_t y = 0; y < f8[k].h; ++y) for (uint32_t x = 0; x < f8[k].w; ++x) {
                const Rgb a = f8[k].at(x, y), b = f16[k].at(x, y);
                const int d = std::max({ std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b) });
                worst = std::max(worst, d); sum += d; ++n; differing += d > 0; big += d > 12;
            }
        }
        // ink presence: both frames must draw the text
        for (uint32_t y = 0; y < f8[0].h; ++y) for (uint32_t x = 0; x < f8[0].w; ++x) {
            const bool a = !near(f8[0].at(x, y), { 245, 245, 240 }, 2), b = !near(f16[0].at(x, y), { 245, 245, 240 }, 2);
            ink += a; inkSame += a == b;
        }
        std::printf("8-bit vs 16-bit atlas on the GPU: %llu pixels, differing %d, worst channel difference %d, mean %.4f, differences above 12: %d, ink pixels %d (same classification %d)\n",
                    (unsigned long long)n, differing, worst, sum / (double)n, big, ink, inkSame);
        if (ink < 500) { std::fprintf(stderr, "text_r16_probe: text did not draw\n"); return 1; }
        if (differing == 0) { std::fprintf(stderr, "text_r16_probe: frames identical, the 16-bit data never reached the sampler\n"); return 1; }
        if (big != 0 || worst > 12) { std::fprintf(stderr, "text_r16_probe: frames differ too much (%d): wrong upload?\n", worst); return 1; }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "text_r16_probe: %s\n", e.what());
        return 1;
    }
    std::printf("text_r16_probe: ok\n");
    return 0;
}
