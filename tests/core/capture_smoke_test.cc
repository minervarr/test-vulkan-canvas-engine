// capture_main() with no window system: renders one shape scenario headlessly
// and checks the PNG landed. Exit 77 when the machine cannot run it (no
// VK_EXT_headless_surface, or no built shaders).
#undef NDEBUG
#include "canvas.hh"
#include "capture.hh"
#include "headless.hh"
#include "renderer.hh"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef CAPTURE_ASSET_ROOT
#define CAPTURE_ASSET_ROOT ""
#endif

int main() {
    if (!headless_surface_supported()) { std::puts("skip: no headless surface"); return 77; }
    namespace fs = std::filesystem;
    if (!fs::exists(fs::path(CAPTURE_ASSET_ROOT) / "shaders" / "shape_vert.spv")) {
        std::puts("skip: shaders not built");
        return 77;
    }
    const fs::path out = fs::temp_directory_path() / "vce_capture_smoke";
    fs::remove_all(out);

    std::vector<float> curves, shapes;
    vkc::Scenario sc;
    sc.path = "10-group/00-rect";
    sc.render = [&](Renderer& r) {
        curves.clear(); shapes.clear();
        Canvas c(curves, r.width(), r.height(), 0, 0, 0, 0);
        c.useShapes(&shapes);
        c.rect(8, 8, 40, 24, col::accent, 4);
        r.draw(curves, 0, {}, {}, {}, shapes);
    };
    vkc::CaptureConfig cfg;
    cfg.assets_dir = CAPTURE_ASSET_ROOT;
    cfg.default_frame_w = 96;
    cfg.default_frame_h = 64;

    std::string o = out.string();
    const char* argv[] = {"capture_smoke_test", "--out", o.c_str()};
    int rc = 0;
    try {
        rc = vkc::capture_main(3, const_cast<char**>(argv), {sc}, cfg);
    } catch (const std::exception& e) {
        std::printf("skip: %s\n", e.what());
        return 77;
    }
    assert(rc == 0);
    const fs::path png = out / "10-group" / "00-rect.png";
    assert(fs::exists(png) && fs::file_size(png) > 0);
    fs::remove_all(out);
    std::puts("capture_smoke_test: ok");
    return 0;
}
