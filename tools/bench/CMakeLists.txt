# canvas_bench: a representative headless UI frame, timed (docs/PERFORMANCE.md,
# "Measured improvements"). Not a test: not registered with CTest, because a
# timing has no pass/fail on a shared machine. Build it in a Release tree:
#
#   cmake -S test-vulkan-canvas-engine -B /tmp/x -DCMAKE_BUILD_TYPE=Release && cmake --build /tmp/x --target canvas_bench
#   /tmp/x/bench/canvas_bench [--iters N] [--res WxH] [--no-map] [--assets DIR]
#
# Needs the font engine (text) and the compiled shaders; exits 77 without them.
if(VCE_WITH_TEXT)
    # The face the text probes use (core/CMakeLists.txt defines VCE_TEST_FONT only in
    # Debug test trees, and a benchmark wants Release): the canonical face when
    # checked in, otherwise the small Latin face of test-vulkan-font-engine (FONT_ENGINE_TEST_DIR).
    # A cache variable so a tree can point at any checked-in face (-DVCE_BENCH_FONT=...).
    # The fallback is the Latin Modern face shipped in the test-vulkan-font-engine assets (the old
    # platform/android font.otf was deleted in engine T16, which made this test skip).
    # Default: the golden face shipped in this repository (assets/fonts/newcomputermodern), then the one in the
    # engine checkout if it has it.
    set(_vce_golden_font "${CMAKE_SOURCE_DIR}/assets/fonts/newcomputermodern/NewCM10-Regular.otf")
    if(NOT EXISTS "${_vce_golden_font}")
        set(_vce_golden_font "${VK_CANVAS_DIR}/assets/fonts/newcomputermodern/NewCM10-Regular.otf")
    endif()
    set(VCE_BENCH_FONT "${_vce_golden_font}"
        CACHE FILEPATH "Face used by canvas_bench and the canvas_scene_hash test")
    # The golden hashes were recorded with the canonical face (NewCM10). With any other face the glyph
    # hashes legitimately differ, so canvas_bench --check-hash then SKIPS (77) instead of failing.
    set(VCE_BENCH_FONT_IS_GOLDEN 0)
    if(EXISTS "${VCE_BENCH_FONT}" AND VCE_BENCH_FONT MATCHES "NewCM10-Regular\\.otf$")
        set(VCE_BENCH_FONT_IS_GOLDEN 1)
    endif()
    if(NOT EXISTS "${VCE_BENCH_FONT}")
        set(VCE_BENCH_FONT "${FONT_ENGINE_TEST_DIR}/assets/fonts/latinmodern/lmroman10-regular.otf")
    endif()
    if(NOT EXISTS "${VCE_BENCH_FONT}")
        message(WARNING "canvas_bench / canvas_scene_hash: no test face found ('${VCE_BENCH_FONT}'); they will exit 77 (SKIPPED). "
            "Pass -DFONT_ENGINE_TEST_DIR=<test-vulkan-font-engine> or -DVCE_BENCH_FONT=<file.otf>.")
    endif()
    add_executable(canvas_bench canvas_bench.cc)
    target_compile_features(canvas_bench PRIVATE cxx_std_17)
    target_compile_definitions(canvas_bench PRIVATE
        BENCH_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/"
        BENCH_FONT="${VCE_BENCH_FONT}"
        BENCH_FONT_IS_GOLDEN=${VCE_BENCH_FONT_IS_GOLDEN})
    target_link_libraries(canvas_bench PRIVATE vk_canvas_text)
    # Optional: --x11 (an X11 window as the surface, for drivers without a headless one).
    find_package(X11 QUIET)
    if(X11_FOUND AND X11_X11_LIB)
        target_sources(canvas_bench PRIVATE x11_bench_surface.cc)
        target_compile_definitions(canvas_bench PRIVATE VCE_BENCH_X11)
        target_include_directories(canvas_bench PRIVATE ${X11_INCLUDE_DIR})
        target_link_libraries(canvas_bench PRIVATE ${X11_X11_LIB})
    endif()
    if(NOT MSVC)
        target_compile_options(canvas_bench PRIVATE -O2 -Wall -Wextra)
    endif()
    if(VCE_DEV_BUILD_SHADERS)
        add_dependencies(canvas_bench compile_canvas_shaders compile_canvas_compute_shaders)
        if(TARGET compile_font_shaders)
            add_dependencies(canvas_bench compile_font_shaders)
        endif()
    endif()
endif()

# Pixel-hash regression: renders fixed scenes (shape UI, curve UI, polygon map, the
# antialiasing grid, empty overlay) and compares an FNV-1a hash of each read-back frame
# with golden_hashes.txt, keyed by device name and size. Output must stay bit-identical
# across shader / readback changes. Skips (77) on a device with no stored entry, without a
# headless surface, or without shaders. Rewrite an entry with --write-hash after an
# intended pixel change (and say so in CHANGELOG.tex).
if(VCE_WITH_TEXT AND BUILD_TESTING)
    add_test(NAME canvas_scene_hash
             COMMAND canvas_bench --check-hash ${CMAKE_CURRENT_SOURCE_DIR}/golden_hashes.txt)
    set_tests_properties(canvas_scene_hash PROPERTIES LABELS gpu SKIP_RETURN_CODE 77)
endif()
