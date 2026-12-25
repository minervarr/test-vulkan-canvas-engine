// SPDX-License-Identifier: AGPL-3.0-or-later
// canvas_bench: a representative UI frame rendered headless N times, with the
// numbers a performance decision needs (docs/PERFORMANCE.md, "Measured
// improvements"). Not a test: it asserts nothing and is not in CTest. Exit 77
// when the machine cannot run it (no headless surface, shaders or font).
//
// The frame (default 1920x1080):
//   * ~1,300 rounded rects through the SDF shape path (cards, rows, a heat grid);
//   * ~310 strings in Sharp mode (text, textCentered, textRight), ~3,400 glyphs;
//   * 7 textured images (one large, six thumbnails);
//   * (--curve-ui) the 1,200-cell heat grid through the curve path instead of the
//     SDF shapes, the content that reaches coverage.slang's per-pixel sort;
//   * a polygon map of 240 translucent, overlapping regions (fillPolygons, ~4,800
//     edges) through the compute overlay path, panning a fraction of a pixel per
//     frame so that the compute pass really runs every frame (--static-map keeps
//     it still: the Renderer then skips the compute pass as unchanged).
//
// Three runs, each reported as p50/p95 over --iters frames:
//   sync   record scene -> draw() -> wait for the GPU. record = CPU building the
//          scene, draw = CPU inside Renderer::draw(), idle->done = the wait after
//          draw() returns. That wait starts from an IDLE GPU, so it includes the
//          driver's wake-up latency (about 2.5 ms on the Intel reference part, the
//          same with and without the polygon map): it is a latency, not the
//          cost of the frame. Do not compare it against pipe/redraw.
//   pipe   the same loop without the wait: the frame interval an app sees when it
//          just keeps drawing (CPU record overlapped with the GPU where the
//          Renderer allows it).
//   redraw draw() of eight pre-built frames back to back, no scene build: the GPU-bound
//          interval, i.e. the GPU cost of one frame plus whatever the Renderer
//          serializes.
//   text   CPU time of the text emission alone: textCentered (measure + emit)
//          against text() at pre-computed positions (emit only).
// Dev options (P1.13):
//   --dump-dir DIR    with --hash: also write each read-back frame as DIR/<scene>.rgba.
//   --x11             an unmapped X11 window instead of the headless surface (NVIDIA has no
//                     VK_EXT_headless_surface). Pick the GPU with VK_LOADER_DRIVERS_SELECT='nvidia*'.
//   --gpu-timing      GPU timestamps per overlay pass (tiling / coverage / composite),
//                     p50 over --iters frames, each frame waited out before reading.
//   --empty-overlay   no scene at all except one fully transparent 2 px triangle in
//                     the corner: the overlay compute pass runs over an "empty" frame.
//   --readback        wall time of Renderer::readbackLastFrame() (p50/p95).
//   --hash            render fixed scenes (see kHashConfigs) and print an FNV-1a 64
//                     hash of each read-back frame; --check-hash FILE compares them
//                     with the stored line for this device name (exit 0/1, 77 when the
//                     device has no entry), --write-hash FILE appends this device.
// `--no-map` drops the polygon map, which turns the overlay path off and gives
// the shape-only frame that gets full two-frame overlap.
#undef NDEBUG
#include "asset_io.hh"
#include "canvas.hh"
#include "font_assets.hh"
#include "headless.hh"
#include "raster_font.hh"
#include "renderer.hh"
#include "renderer_vk.hh"
#include "text_atlas.hh"
#include "text_canvas.hh"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef VCE_BENCH_X11
#include "x11_bench_surface.hh"
#endif
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#ifndef BENCH_ASSET_ROOT
#define BENCH_ASSET_ROOT ""
#endif
#ifndef BENCH_FONT_IS_GOLDEN
#define BENCH_FONT_IS_GOLDEN 1
#endif
#ifndef BENCH_FONT
#define BENCH_FONT ""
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
        return got == out.size() && !out.empty();
    }
};

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

uint64_t fnv1a(const std::vector<uint8_t>& v) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : v) { h ^= b; h *= 1099511628211ull; }
    return h;
}

struct Stats { double p50 = 0, p95 = 0, mean = 0; };
Stats stats(std::vector<double> v) {
    Stats s;
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    auto pct = [&](double p) { return v[std::min(v.size() - 1, size_t(p * double(v.size())))]; };
    s.p50 = pct(0.50);
    s.p95 = pct(0.95);
    for (double x : v) s.mean += x;
    s.mean /= double(v.size());
    return s;
}

// Deterministic pseudo-random numbers: the scene is identical on every run.
struct Rng {
    uint32_t s = 0x9e3779b9u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return float(next() & 0xffffff) / float(0x1000000); }
};

const char* kWords[] = {"Overview", "Revenue", "Latency", "Region", "Sessions", "Errors",
                        "Throughput", "Queue", "Cache", "Deploy", "Alerts", "Budget",
                        "Forecast", "Inventory", "Capacity", "Uptime", "Retention", "Orders"};

struct Scene {
    uint32_t w, h;
    std::vector<float> mapXY;      // all polygon points
    std::vector<int>   mapLens;    // points per polygon
    std::vector<Color> mapColors;
    TextureHandle tex = kInvalidTexture;
    std::vector<std::string> labels;

    void init(uint32_t width, uint32_t height) {
        w = width; h = height;
        Rng r;
        // Polygon map: a 24 x 10 grid of jittered 20-gon blobs that overlap their
        // neighbours, in the middle of the screen.
        const float mx = 350, my = 80, mw = float(w) - 720, mh = float(h) - 280;
        const int cols = 24, rows = 10, verts = 20;
        for (int j = 0; j < rows; ++j) for (int i = 0; i < cols; ++i) {
            const float cx = mx + (float(i) + 0.5f) * mw / cols;
            const float cy = my + (float(j) + 0.5f) * mh / rows;
            const float rad = 0.62f * std::min(mw / cols, mh / rows) * 1.4f;
            for (int k = 0; k < verts; ++k) {
                const float a = 6.2831853f * float(k) / float(verts);
                const float rr = rad * (0.75f + 0.5f * r.f());
                mapXY.push_back(cx + rr * std::cos(a));
                mapXY.push_back(cy + rr * std::sin(a));
            }
            mapLens.push_back(verts);
            mapColors.push_back(Color{0.2f + 0.6f * r.f(), 0.3f + 0.5f * r.f(), 0.4f + 0.5f * r.f(), 0.55f});
        }
        for (int i = 0; i < 400; ++i)
            labels.push_back(std::string(kWords[r.next() % 18]) + " " + std::to_string(r.next() % 9000 + 100));
    }

    // One frame into the caller's reusable buffers. withMap=false drops the
    // polygon map (and with it the overlay path).
    // `pan` shifts the whole map by that many pixels: the Renderer re-runs the
    // compute rasterizer only when the curve records change, so a static map is a
    // cache hit after the first frame and a panning one (the interactive case) is
    // a full tiling + coverage pass every frame.
    void build(Canvas& c, TextCanvas& tc, bool withMap, float pan, std::vector<float>* shapesOut,
               bool curveUi, bool emptyOverlay = false, bool overlayOnly = false) const {
        if (emptyOverlay) {
            // Nothing but a transparent winding triangle: the compute pass runs, the result is empty.
            const float t[6] = {2 + pan, 2, 6 + pan, 2, 2 + pan, 6};
            const int n = 3;
            c.fillPolygons(t, &n, 1, Color{0, 0, 0, 0});
            return;
        }
        Rng r;
        std::vector<float> pts;
        const float W = float(w), H = float(h);
        const Color bg{0.09f, 0.10f, 0.12f, 1}, card{0.15f, 0.17f, 0.20f, 1}, ink{0.92f, 0.94f, 0.96f, 1},
                    dim{0.60f, 0.64f, 0.70f, 1}, acc{0.25f, 0.55f, 0.95f, 1};
        if (!overlayOnly) {
        c.rect(0, 0, W, H, bg);
        c.rect(0, 0, W, 64, card);
        tc.text("Operations dashboard", 24, 14, 28, ink);
        tc.textRight("Last update 12:04:11", W - 24, 20, 18, dim);
        }
        // Left sidebar: 40 rows, a name and a right-aligned value each.
        for (int i = 0; !overlayOnly && i < 40; ++i) {
            const float y = 80 + float(i) * 24;
            c.rect(12, y, 316, 22, (i % 5 == 0) ? acc : card, 6);
            tc.text(labels[size_t(i)], 22, y + 2, 16, ink);
            tc.textRight(labels[size_t(i + 40)], 318, y + 2, 16, dim);
        }
        // Right panel: a 24 x 50 heat grid and a label column.
        // With curveUi the grid goes through the curve (compute) path instead of the
        // SDF shapes: what a rotated UI or bitmap text costs, and the only content
        // that reaches coverage.slang's per-pixel curve sort.
        if (curveUi) c.useShapes(nullptr);
        for (int j = 0; j < 50; ++j) for (int i = 0; i < 24; ++i) {
            const float v = r.f();
            c.rect(1566 + pan * 0.5f + float(i) * 14.5f, 80 + float(j) * 16.0f, 12, 13, Color{v, 0.3f + 0.4f * v, 1.0f - v, 1}, 3);
        }
        if (curveUi) c.useShapes(shapesOut);
        // Bottom: 50 bars and 20 centered captions.
        if (!overlayOnly) {
        for (int i = 0; i < 50; ++i) {
            const float v = 20 + 140 * r.f();
            c.rect(360 + float(i) * 22, H - 30 - v, 16, v, acc, 4);
        }
        for (int i = 0; i < 20; ++i)
            tc.textCentered(labels[size_t(100 + i)], 380 + float(i) * 55, H - 28, 14, dim);
        // Cards with a title, a figure and a caption: the bulk of the text.
        for (int j = 0; j < 4; ++j) for (int i = 0; i < 6; ++i) {
            const float x = 360 + float(i) * 200, y = H - 262 + float(j) * 54;
            c.rect(x, y, 190, 48, card, 8);
            tc.text(labels[size_t(120 + j * 6 + i)], x + 10, y + 6, 15, ink);
            tc.textCentered(labels[size_t(160 + j * 6 + i)], x + 95, y + 26, 18, acc);
        }
        for (int i = 0; i < 160; ++i)
            tc.text(labels[size_t(200 + i % 200)], 1566 + float((i % 4) * 90), 890 + float(i / 4) * 4.0f, 11, dim);
        // Images: one large, six thumbnails.
        c.image(tex, 1566, 884, 340, 170);
        for (int i = 0; i < 6; ++i) c.image(tex, 360 + float(i) * 70, 56, 60, 20);
        }
        // Polygon map: overlay (compute) path.
        if (withMap)
            for (size_t i = 0, off = 0; i < mapLens.size(); ++i) {
                pts.assign(mapXY.begin() + long(off * 2), mapXY.begin() + long((off + size_t(mapLens[i])) * 2));
                for (size_t k = 0; k < pts.size(); k += 2) { pts[k] += pan; pts[k + 1] += pan * 0.5f; }
                c.fillPolygons(pts.data(), &mapLens[i], 1, mapColors[i]);
                off += size_t(mapLens[i]);
            }
    }
};

}  // namespace

int main(int argc, char** argv) {
    int iters = 300, warmup = 40;
    uint32_t W = 1920, H = 1080;
    bool withMap = true, doText = true, panMap = true, curveUi = false;
    bool useX11 = false, overlayOnly = false, emptyOverlay = false, gpuTiming = false, doReadback = false, doHash = false;
    std::string checkHash, writeHash, dumpDir;
    std::string assetRoot = BENCH_ASSET_ROOT;   // --assets DIR: A/B a shader change without a rebuild
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--iters") && i + 1 < argc) iters = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--warmup") && i + 1 < argc) warmup = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--res") && i + 1 < argc) std::sscanf(argv[++i], "%ux%u", &W, &H);
        else if (!std::strcmp(argv[i], "--assets") && i + 1 < argc) { assetRoot = argv[++i]; if (!assetRoot.empty() && assetRoot.back() != '/') assetRoot += '/'; }
        else if (!std::strcmp(argv[i], "--no-map")) withMap = false;
        else if (!std::strcmp(argv[i], "--static-map")) panMap = false;
        else if (!std::strcmp(argv[i], "--curve-ui")) curveUi = true;
        else if (!std::strcmp(argv[i], "--no-text-ab")) doText = false;
        else if (!std::strcmp(argv[i], "--empty-overlay")) emptyOverlay = true;
        else if (!std::strcmp(argv[i], "--dump-dir") && i + 1 < argc) { dumpDir = argv[++i]; doHash = true; }
        else if (!std::strcmp(argv[i], "--x11")) useX11 = true;
        else if (!std::strcmp(argv[i], "--gpu-timing")) gpuTiming = true;
        else if (!std::strcmp(argv[i], "--readback")) doReadback = true;
        else if (!std::strcmp(argv[i], "--hash")) doHash = true;
        else if (!std::strcmp(argv[i], "--check-hash") && i + 1 < argc) { doHash = true; checkHash = argv[++i]; }
        else if (!std::strcmp(argv[i], "--write-hash") && i + 1 < argc) { doHash = true; writeHash = argv[++i]; }
    }
    if (!useX11 && !headless_surface_supported()) { std::fprintf(stderr, "canvas_bench: no headless surface\n"); return 77; }
    RootReader assets;
    assets.root = assetRoot;
    std::vector<uint8_t> probe;
    if (!assets.read("shaders/coverage.spv", probe) || !assets.read(BENCH_FONT, probe)) {
        std::fprintf(stderr, "canvas_bench: shaders or font missing\n");
        return 77;
    }
    try {
        HeadlessSurfaceProvider headlessSurface(W, H);
        SurfaceProvider* surfacePtr = &headlessSurface;
#ifdef VCE_BENCH_X11
        std::unique_ptr<SurfaceProvider> x11Surface;
        if (useX11) {
            x11Surface = makeX11BenchSurface(W, H);
            if (!x11Surface) { std::fprintf(stderr, "canvas_bench: no X11 display\n"); return 77; }
            surfacePtr = x11Surface.get();
        }
#else
        if (useX11) { std::fprintf(stderr, "canvas_bench: built without X11 (--x11)\n"); return 77; }
#endif
        Renderer renderer(*surfacePtr, assets, 3);
        renderer.setPresentEnabled(false);
        std::printf("device: %s%s, %ux%u, map=%s%s%s, iters=%d\n", renderer.deviceName().c_str(),
                    renderer.isSoftwareDevice() ? " [SOFTWARE]" : "", renderer.width(), renderer.height(),
                    withMap ? "on" : "off", withMap && !panMap ? " (static)" : "", curveUi ? ", curve-ui" : "", iters);

        RasterFont font;
        VfeAssets fontAssets(assets);
        if (!font.open(fontAssets, BENCH_FONT)) { std::fprintf(stderr, "canvas_bench: font open failed\n"); return 77; }
        std::vector<uint32_t> cps;
        for (uint32_t cp = 32; cp < 127; ++cp) cps.push_back(cp);
        if (font.ensureGlyphs(cps, {11, 14, 15, 16, 18, 28}) < 0) { std::fprintf(stderr, "bake failed\n"); return 1; }
        vce::uploadTextAtlas(renderer, font);

        std::vector<uint8_t> px(64 * 32 * 4);
        for (size_t i = 0; i < px.size(); i += 4) { px[i] = uint8_t(i); px[i + 1] = uint8_t(i >> 3); px[i + 2] = 200; px[i + 3] = 255; }
        Scene scene;
        scene.init(renderer.width(), renderer.height());
        scene.tex = renderer.create_texture(px.data(), 64, 32, false);

        struct FrameBuf { std::vector<float> curves, quads, shapes; std::vector<ImageDraw> images; };
        uint64_t frameNo = 0;
        auto buildInto = [&](FrameBuf& f) {
            f.curves.clear(); f.quads.clear(); f.shapes.clear(); f.images.clear();
            Canvas canvas(f.curves, renderer.width(), renderer.height(), 0, 0, 0, 0);
            canvas.useShapes(&f.shapes);
            canvas.useImages(&f.images);
            TextCanvas& tc = TextCanvas::of(canvas);
            tc.useTextAtlas(&font, &f.quads);
            scene.build(canvas, tc, withMap, panMap ? float(frameNo++ % 100) * 0.37f : 0.0f, &f.shapes, curveUi, emptyOverlay, overlayOnly);
        };
        if (gpuTiming && !renderer.setGpuTiming(true)) { std::fprintf(stderr, "canvas_bench: no timestamp support\n"); return 77; }
        FrameBuf cur;
        auto buildFrame = [&]() { buildInto(cur); };
        auto drawCur = [&]() { renderer.draw(cur.curves, 0, cur.images, {}, cur.quads, cur.shapes); };
        auto& curves = cur.curves; auto& quads = cur.quads; auto& shapes = cur.shapes; auto& images = cur.images;

        VkDevice dev = vce::vk::device(renderer);
        VkQueue queue = vce::vk::queue(renderer);
        (void)dev;

        // First frame also bakes anything missing; then warm up. The warm-up is
        // one second of back-to-back frames on top of `warmup`, so the iGPU is
        // at its working clock before the first measurement.
        buildFrame();
        std::printf("scene: %zu curve records, %zu shape quads, %zu glyph quads, %zu images\n",
                    curves.size() / 20, shapes.size() / 14 / 6, quads.size() / 9 / 6, images.size());
        for (int i = 0; i < warmup; ++i) { buildFrame(); drawCur(); vkQueueWaitIdle(queue); }
        for (auto t = Clock::now(); ms_since(t) < 1000.0;) { buildFrame(); drawCur(); }
        vkQueueWaitIdle(queue);

        if (doHash) {
            // Fixed scenes, read back and hashed. Same binary + same device = same hashes;
            // across devices they may differ (float rounding), so the stored file is keyed by name.
            struct Cfg { const char* name; bool map, curve, empty; int grid; bool ovl = false; };
            static const Cfg kHashConfigs[] = {
                {"empty", false, false, true, 1}, {"ui-curves", false, true, false, 1},
                {"map", true, false, false, 1},    {"map-grid4", true, false, false, 4},
                {"ui-curves+map-grid4", true, true, false, 4},
                // overlay compute output only (no shapes/text/images): the cross-GPU comparison
                {"ovl-curves", false, true, false, 1, true}, {"ovl-map", true, false, false, 1, true},
                {"ovl-map-grid4", true, true, false, 4, true}};
            const bool sm = panMap; panMap = false;
            std::vector<std::pair<std::string, uint64_t>> out;
            for (const Cfg& k : kHashConfigs) {
                withMap = k.map; curveUi = k.curve; emptyOverlay = k.empty; overlayOnly = k.ovl; renderer.setFillGrid(k.grid);
                buildFrame(); drawCur(); vkQueueWaitIdle(queue);
                buildFrame(); drawCur(); vkQueueWaitIdle(queue);
                std::vector<uint8_t> img; uint32_t iw = 0, ih = 0;
                if (!renderer.readbackLastFrame(img, iw, ih)) { std::fprintf(stderr, "canvas_bench: readback failed\n"); return 1; }
                out.emplace_back(k.name, fnv1a(img));
                if (!dumpDir.empty()) {   // raw RGBA8, for pixel diffs between devices/builds
                    std::ofstream f(dumpDir + "/" + k.name + ".rgba", std::ios::binary);
                    f.write(reinterpret_cast<const char*>(img.data()), std::streamsize(img.size()));
                }
                std::printf("hash %-22s %016llx\n", k.name, (unsigned long long)out.back().second);
            }
            panMap = sm;
            const std::string key = renderer.deviceName() + " " + std::to_string(renderer.width()) + "x" + std::to_string(renderer.height());
            if (!writeHash.empty()) {
                std::ofstream f(writeHash, std::ios::app);
                f << key << "\t";
                for (auto& o : out) { char b[40]; std::snprintf(b, sizeof b, "%016llx ", (unsigned long long)o.second); f << b; }
                f << "\n";
            }
            if (!checkHash.empty()) {
#if !BENCH_FONT_IS_GOLDEN
                // The stored hashes were recorded with the NewCM10 face; with another face they differ by design.
                std::fprintf(stderr, "canvas_bench: tipografia distinta de la del golden (se usa %s, el golden es de NewCM10-Regular.otf); "
                             "no se regenera en silencio\n", BENCH_FONT);
                return 77;
#endif
                std::ifstream f(checkHash);
                std::string ln;
                std::string storedDevices;   // device names present in the golden file (for the SKIP message)
                const std::string devPrefix = renderer.deviceName() + " ";
                bool sameDevice = false;
                while (std::getline(f, ln)) {
                    if (ln.compare(0, devPrefix.size(), devPrefix) == 0) sameDevice = true;
                    const size_t tab = ln.find('\t');
                    if (tab != std::string::npos) storedDevices += (storedDevices.empty() ? "" : "; ") + ln.substr(0, tab);
                    if (ln.compare(0, key.size() + 1, key + "\t") != 0) continue;
                    std::string want;
                    for (auto& o : out) { char b[40]; std::snprintf(b, sizeof b, "%016llx ", (unsigned long long)o.second); want += b; }
                    const bool ok = ln.substr(key.size() + 1) == want;
                    std::printf("hash check (%s): %s\n", key.c_str(), ok ? "identical" : "DIFFERENT");
                    return ok ? 0 : 1;
                }
                // SKIP (77), never a silent regeneration: the golden belongs to other GPU(s) / size(s).
                if (!sameDevice)
                    std::fprintf(stderr, "canvas_bench: GPU distinta de la del golden: %s; no se regenera en silencio "
                                 "(golden de: %s)\n", renderer.deviceName().c_str(), storedDevices.c_str());
                else
                    std::fprintf(stderr, "canvas_bench: sin hashes guardados para '%s' (mismo dispositivo, otro tamano); "
                                 "no se regenera en silencio (golden de: %s)\n", key.c_str(), storedDevices.c_str());
                return 77;
            }
            return 0;
        }

        if (gpuTiming) {
            std::vector<double> t1, t2, t3;
            for (int i = 0; i < iters; ++i) {
                buildFrame(); drawCur(); vkQueueWaitIdle(queue);
                const auto g = renderer.gpuPassTimes();
                if (!g.valid) continue;
                t1.push_back(g.tilingMs); t2.push_back(g.coverageMs); t3.push_back(g.compositeMs);
            }
            auto line = [](const char* name, const Stats& s) {
                std::printf("  %-14s p50 %8.3f  p95 %8.3f  mean %8.3f ms\n", name, s.p50, s.p95, s.mean);
            };
            std::printf("gpu-timing (%zu timed frames):\n", t1.size());
            line("tiling", stats(t1)); line("coverage", stats(t2)); line("composite", stats(t3));
            return 0;
        }

        if (doReadback) {
            std::vector<double> rb;
            std::vector<uint8_t> img; uint32_t iw = 0, ih = 0;
            buildFrame(); drawCur(); vkQueueWaitIdle(queue);
            for (int i = 0; i < iters; ++i) {
                auto t = Clock::now();
                if (!renderer.readbackLastFrame(img, iw, ih)) { std::fprintf(stderr, "readback failed\n"); return 1; }
                rb.push_back(ms_since(t));
            }
            const Stats s = stats(rb);
            std::printf("readback (%ux%u, idle GPU): p50 %8.3f  p95 %8.3f  mean %8.3f ms\n", iw, ih, s.p50, s.p95, s.mean);
            // draw + readback each frame: what an exporter pays per frame
            rb.clear();
            for (int i = 0; i < iters; ++i) {
                auto t = Clock::now();
                buildFrame(); drawCur();
                renderer.readbackLastFrame(img, iw, ih);
                rb.push_back(ms_since(t));
            }
            const Stats s2 = stats(rb);
            std::printf("record+draw+readback per frame: p50 %8.3f  p95 %8.3f  mean %8.3f ms\n", s2.p50, s2.p95, s2.mean);
            return 0;
        }

        // sync
        std::vector<double> rec, drw, gpu, tot;
        for (int i = 0; i < iters; ++i) {
            auto t0 = Clock::now();
            buildFrame();
            const double r = ms_since(t0);
            auto t1 = Clock::now();
            drawCur();
            const double d = ms_since(t1);
            auto t2 = Clock::now();
            vkQueueWaitIdle(queue);
            const double g = ms_since(t2);
            rec.push_back(r); drw.push_back(d); gpu.push_back(g); tot.push_back(r + d + g);
        }
        auto line = [](const char* name, const Stats& s) {
            std::printf("  %-14s p50 %8.3f  p95 %8.3f  mean %8.3f ms\n", name, s.p50, s.p95, s.mean);
        };
        std::printf("sync:\n");
        line("record(cpu)", stats(rec)); line("draw(cpu)", stats(drw)); line("idle->done", stats(gpu)); line("frame", stats(tot));

        // pipelined: frame interval, no wait.
        std::vector<double> gap;
        vkQueueWaitIdle(queue);
        auto tprev = Clock::now();
        for (int i = 0; i < iters; ++i) {
            buildFrame();
            drawCur();
            auto now = Clock::now();
            gap.push_back(std::chrono::duration<double, std::milli>(now - tprev).count());
            tprev = now;
        }
        vkQueueWaitIdle(queue);
        std::printf("pipe:\n");
        line("interval", stats(gap));

        // redraw: eight pre-built frames (eight pan phases) cycled with no scene
        // build, so the GPU-bound interval is measured with the compute pass
        // still running every frame.
        std::vector<double> rd;
        std::vector<FrameBuf> pre(8);
        for (auto& f : pre) buildInto(f);
        vkQueueWaitIdle(queue);
        tprev = Clock::now();
        for (int i = 0; i < iters; ++i) {
            FrameBuf& f = pre[size_t(i) % pre.size()];
            renderer.draw(f.curves, 0, f.images, {}, f.quads, f.shapes);
            auto now = Clock::now();
            rd.push_back(std::chrono::duration<double, std::milli>(now - tprev).count());
            tprev = now;
        }
        vkQueueWaitIdle(queue);
        std::printf("redraw:\n");
        line("interval", stats(rd));

        // text A/B: CPU only, buffers reused. 320 centered labels per rep.
        if (doText) {
            std::vector<double> centred, plain;
            std::vector<float> q;
            std::vector<float> xs(320);
            Canvas c(curves, renderer.width(), renderer.height(), 0, 0, 0, 0);
            TextCanvas& tc = TextCanvas::of(c);
            tc.useTextAtlas(&font, &q);
            for (size_t k = 0; k < xs.size(); ++k) xs[k] = 500.0f - 0.5f * tc.textWidth(scene.labels[k], 16);
            for (int rep = 0; rep < iters; ++rep) {
                q.clear();
                auto t = Clock::now();
                for (size_t k = 0; k < xs.size(); ++k) tc.textCentered(scene.labels[k], 500, float(20 + (k % 40) * 20), 16, Color{1, 1, 1, 1});
                centred.push_back(ms_since(t));
                q.clear();
                t = Clock::now();
                for (size_t k = 0; k < xs.size(); ++k) tc.text(scene.labels[k], xs[k], float(20 + (k % 40) * 20), 16, Color{1, 1, 1, 1});
                plain.push_back(ms_since(t));
            }
            std::printf("text (320 strings):\n");
            line("centered", stats(centred)); line("text@x", stats(plain));
        }
        renderer.destroy_texture(scene.tex);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "canvas_bench: %s\n", e.what());
        return 77;
    }
    return 0;
}
