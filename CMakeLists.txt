# SPDX-License-Identifier: AGPL-3.0-or-later
# test-vulkan-canvas-engine: tests, probes, benchmarks and developer tools of vulkan_canvas_engine (vk_canvas).
# The engine lives in a SIBLING repository (src-vulkan-canvas-engine); the documentation (manual, Lean proofs)
# in another sibling (doc-vulkan-canvas-engine); the font engine (src-vulkan-font-engine, its test fonts in
# test-vulkan-font-engine) and vk_compute (src-vulkan-compute-engine) are also siblings. Nothing is nested; override the
# paths with the cache variables below (the old names VK_CANVAS_DIR / FONT_ENGINE_DIR / VKC_DIR still work).
#
#   cmake -S test-vulkan-canvas-engine -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
#   cmake --build build && ctest --test-dir build --output-on-failure
#
# Unit tests need no GPU. The probes and the capture tool need a Vulkan device and built shaders; they
# skip themselves (exit 77) when the environment is missing. (This file replaces the old dev/CMakeLists.txt
# superbuild and the test sections of core/, ui/ and app_shell/ CMakeLists.txt.)
cmake_minimum_required(VERSION 3.22)

project(vk_canvas_tests LANGUAGES C CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)

# ── Sibling repositories ─────────────────────────────────────────────────────
set(VK_CANVAS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../src-vulkan-canvas-engine CACHE PATH
    "Path of the engine repository (src-vulkan-canvas-engine: the directory containing core/)")
set(VCE_DOC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../doc-vulkan-canvas-engine CACHE PATH
    "Path of the documentation repository (doc-vulkan-canvas-engine): test catalogue and Lean proofs")
set(VKC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../src-vulkan-compute-engine CACHE PATH
    "vk_compute checkout (src-vulkan-compute-engine; optional: the interop test skips without it)")
set(FONT_ENGINE_TEST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../test-vulkan-font-engine CACHE PATH
    "test-vulkan-font-engine checkout (the Latin Modern test face used by the text probes)")
get_filename_component(VK_CANVAS_DIR "${VK_CANVAS_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
get_filename_component(VCE_DOC_DIR "${VCE_DOC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
if(NOT EXISTS "${VK_CANVAS_DIR}/core/CMakeLists.txt")
    message(FATAL_ERROR
        "test-vulkan-canvas-engine: the engine (src-vulkan-canvas-engine) was not found at '${VK_CANVAS_DIR}'.\n"
        "Place src-vulkan-canvas-engine next to test-vulkan-canvas-engine, or pass -DVK_CANVAS_DIR=/path/to/src-vulkan-canvas-engine.")
endif()
if(NOT EXISTS "${VCE_DOC_DIR}/manual/chapters")
    message(WARNING "test-vulkan-canvas-engine: doc-vulkan-canvas-engine not found at '${VCE_DOC_DIR}'. "
                    "The meta tests canvas_catalog_check and canvas_lean_proofs will FAIL with a message. "
                    "Pass -DVCE_DOC_DIR=/path/to/doc-vulkan-canvas-engine.")
endif()

# Every ctest test must have an entry in the manual's test catalogue (doc_ manual appendix).
find_package(Python3 COMPONENTS Interpreter)
if(BUILD_TESTING AND Python3_FOUND)
    add_test(NAME canvas_catalog_check
             COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_test_catalog.py
                     ${VCE_DOC_DIR}/manual/chapters/appendix-test-catalogue.tex)
    set_tests_properties(canvas_catalog_check PROPERTIES LABELS unit)
endif()

# Formal proofs (Lean 4, models of layout and animation formulas; see doc_ proofs/). Skipped (77) without `lake`.
if(BUILD_TESTING)
    add_test(NAME canvas_lean_proofs COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tools/lean_check.sh ${VCE_DOC_DIR}/proofs)
    set_tests_properties(canvas_lean_proofs PROPERTIES LABELS proofs SKIP_RETURN_CODE 77)
endif()

# FONT_ENGINE_DIR (default: the sibling ../src-vulkan-font-engine) and VCE_WITH_TEXT.
# -DVCE_WITH_TEXT=OFF configures shapes only and never looks for the engine.
include(${VK_CANVAS_DIR}/cmake/VceFontEngine.cmake)

# Hand-written dev switches (were in dev/CMakeLists.txt).
option(VCE_DEV_BUILD_PLATFORM
    "Build the Linux/Wayland backend" ON)
option(VCE_DEV_BUILD_CAPTURE
    "Build the headless capture runner and its smoke test (no platform backend)" ON)
option(VCE_DEV_BUILD_APP_SHELL
    "Build the application shell and its CPU-only tests" ON)
option(VCE_DEV_BUILD_SHADERS
    "Compile the Slang shaders the GPU probes need" ON)
option(VCE_DEV_SANITIZE
    "Build the dev tree with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(VCE_DEV_BUILD_FUZZ
    "Build the libFuzzer harnesses under tools/fuzz (clang only)" OFF)
option(VCE_DEV_BUILD_SIZE_PROBES
    "Build the feature-isolated link probes used by tools/size_report.sh" OFF)
option(VCE_DEV_LTO
    "Build and link the dev tree with interprocedural optimization" OFF)

if(VCE_DEV_LTO)
    # The module option is defined in core/CMakeLists.txt; set it before that
    # directory is added so its targets (and the probes/tests defined below) are
    # compiled and linked with LTO.
    set(VCE_CANVAS_LTO ON CACHE BOOL "Compile vk_canvas targets with IPO" FORCE)
endif()

if(VCE_DEV_SANITIZE)
    if(MSVC)
        message(FATAL_ERROR "VCE_DEV_SANITIZE is for clang/gcc, not MSVC")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# GPU probes and the headless smoke test read <build>/assets/shaders. The engine repository owns every
# canvas shader (overlay/image/shape and the composite/tiling/coverage overlay path); the font engine
# owns only text_*.
if(VCE_DEV_BUILD_SHADERS)
    include(${VK_CANVAS_DIR}/cmake/VceShaders.cmake)
    vce_compile_slang(compile_canvas_shaders
        ${CMAKE_BINARY_DIR}/assets/shaders
        ${VK_CANVAS_DIR}/shaders_src
        composite_vert
        composite_frag
        overlay_vert
        overlay_frag
        image_vert
        image_frag
        shape_vert
        shape_frag
    )
    vce_compile_slang_stage(compile_canvas_compute_shaders
        ${CMAKE_BINARY_DIR}/assets/shaders
        ${VK_CANVAS_DIR}/shaders_src
        compute
        tiling
        coverage
    )
    if(VCE_WITH_TEXT)
        vce_require_font_engine()
        vce_compile_slang(compile_font_shaders
            ${CMAKE_BINARY_DIR}/assets/shaders
            ${FONT_ENGINE_DIR}/shaders_src
            text_vert
            text_frag
        )
    endif()
endif()

add_subdirectory(${VK_CANVAS_DIR}/core core)

# ── Pure-logic tests of core/ (were core/CMakeLists.txt) ─────────────────────
#
# They compile their module source directly, so they never need a Vulkan device, a shader or a window.
set(VCE_CORE_COLOR_DIR ${VK_CANVAS_DIR}/core/color)
set(VCE_CORE_GEOM_DIR  ${VK_CANVAS_DIR}/core/geom)
set(VCE_CORE_PAINT_DIR ${VK_CANVAS_DIR}/core/paint)
set(VCE_CORE_BASE_DIR  ${VK_CANVAS_DIR}/core/base)
set(VCE_CORE_INPUT_DIR ${VK_CANVAS_DIR}/core/input)
set(VCE_CORE_LAYOUT_DIR ${VK_CANVAS_DIR}/core/layout)
set(VCE_CORE_DRAW_DIR  ${VK_CANVAS_DIR}/core/draw)
set(VCE_CORE_TEXT_DIR  ${VK_CANVAS_DIR}/core/text)
set(VCE_CORE_GPU_DIR   ${VK_CANVAS_DIR}/core/gpu)
set(VCE_CORE_TESTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tests/core)
set(VCE_CORE_SRC_DIR   ${VK_CANVAS_DIR}/core)

if(NOT ANDROID AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(VCE_CORE_INCLUDE_DIRS
        ${VCE_CORE_COLOR_DIR}
        ${VCE_CORE_GEOM_DIR}
        ${VCE_CORE_PAINT_DIR}
        ${VCE_CORE_BASE_DIR}
        ${VCE_CORE_INPUT_DIR}
        ${VCE_CORE_LAYOUT_DIR}
        ${VCE_CORE_DRAW_DIR}
        ${VCE_CORE_TEXT_DIR}
        ${VCE_CORE_GPU_DIR}
    )

    function(vce_add_pure_test name)
        # Extra sources are named relative to the engine's core/ directory.
        set(_srcs)
        foreach(_s ${ARGN})
            list(APPEND _srcs ${VCE_CORE_SRC_DIR}/${_s})
        endforeach()
        add_executable(${name} ${VCE_CORE_TESTS_DIR}/${name}.cc ${_srcs})
        target_include_directories(${name} PRIVATE ${VCE_CORE_INCLUDE_DIRS} ${VCE_CORE_TESTS_DIR})
        target_compile_features(${name} PRIVATE cxx_std_17)
        # The value libraries are static and CPU-only; unused ones are not pulled.
        target_link_libraries(${name} PRIVATE vce_paint vce_color vce_geom)
        if(MSVC)
            target_compile_options(${name} PRIVATE /W3 /utf-8)
        else()
            target_compile_options(${name} PRIVATE -Wall -Wextra)
        endif()
        if(BUILD_TESTING)
            add_test(NAME ${name} COMMAND $<TARGET_FILE:${name}>)
            set_tests_properties(${name} PROPERTIES LABELS unit)
        endif()
    endfunction()

    # text_cover_test pins the two text-edge formulas text_frag.slang implements.
    # The shader cannot be executed from here. Header only — no Vulkan, no font.
    vce_add_pure_test(text_cover_test)
    # Colour conversions/palette and paint/stroke/geometry values: plain asserts.
    vce_add_pure_test(color_test)
    # Lean model (lean/CanvasProofs.lean) against the colour packing and easing code; float facts measured.
    vce_add_pure_test(color_math_test base/animated_float.cc)
    target_include_directories(color_math_test PRIVATE ${VK_CANVAS_DIR}/app_shell)
    # not a test: fromBgr8/fromRgba8 lookup table against the division it replaced
    add_executable(color_bench EXCLUDE_FROM_ALL ${VCE_CORE_TESTS_DIR}/color_bench.cc)
    target_include_directories(color_bench PRIVATE ${VCE_CORE_INCLUDE_DIRS})
    target_link_libraries(color_bench PRIVATE vce_color)
    target_compile_options(color_bench PRIVATE -O2)
    vce_add_pure_test(paint_test)
    vce_add_pure_test(layout_test layout/layout.cc)
    vce_add_pure_test(animated_float_test base/animated_float.cc)
    vce_add_pure_test(frame_input_test input/frame_input.cc)
    vce_add_pure_test(output_target_test gpu/output_target.cc)
    # output_target.hh is Vulkan-free now; the test is pure and links no loader.

    vce_add_pure_test(gesture_test input/gesture.cc)
    vce_add_pure_test(text_buffer_test base/text_buffer.cc)
    vce_add_pure_test(undo_redo_test base/undo_redo.cc base/text_buffer.cc)
    # Pure mapping of VkResult to the recovery action draw() takes.
    vce_add_pure_test(vk_result_test)
    # Canvas is an emitter; the test inspects the float records directly. It
    # links no font: draw has none.
    vce_add_pure_test(canvas_records_test draw/canvas.cc)
    if(VCE_WITH_TEXT)
        # Text-fit correctness plus an allocation bound that catches a return to
        # per-prefix measurement in wrapText().
        vce_add_pure_test(text_fit_test draw/canvas.cc text/text_canvas.cc text/text_util.cc)
        target_link_libraries(text_fit_test PRIVATE font_core font_gpu)

        # No-font Debug assert (fork death test) and the deprecated rename aliases.
        # Links vk_canvas_text because it names Renderer (renderer.hh).
        vce_add_pure_test(text_api_test)
        target_link_libraries(text_api_test PRIVATE vk_canvas_text)
    endif()

    # No executable work: the static_asserts are the test. Linking the core
    # target supplies the Vulkan and font-engine include paths.
    vce_add_pure_test(owner_semantics_test)
    target_link_libraries(owner_semantics_test PRIVATE vk_canvas_engine)

    if(VCE_WITH_TEXT)
        # Font for the text probes: the engine's canonical face when checked in,
        # otherwise the small Latin face shipped with test-vulkan-font-engine (assets/fonts).
        # If neither exists the probes still build and skip with exit 77.
        set(VCE_TEST_FONT_PRIMARY
            "${VK_CANVAS_DIR}/assets/fonts/newcomputermodern/NewCM10-Regular.otf"
            CACHE FILEPATH "Preferred face for the text probes")
        set(VCE_TEST_FONT_FALLBACK
            "${FONT_ENGINE_TEST_DIR}/assets/fonts/latinmodern/lmroman10-regular.otf"
            CACHE FILEPATH "Face used when the preferred one is not checked in")
        set(VCE_TEST_FONT "${VCE_TEST_FONT_PRIMARY}")
        if(NOT EXISTS "${VCE_TEST_FONT}")
            set(VCE_TEST_FONT "${VCE_TEST_FONT_FALLBACK}")
        endif()
        if(NOT EXISTS "${VCE_TEST_FONT}")
            message(WARNING "test-vulkan-canvas-engine: no text test face found ('${VCE_TEST_FONT}'). "
                "text_paths_test, text_edge_probe, text_r16_probe, gpu_smoke_test and canvas_scene_hash will "
                "exit 77 (SKIPPED) without checking anything. Put test-vulkan-font-engine next to this "
                "repository or pass -DFONT_ENGINE_TEST_DIR=<dir> / -DVCE_TEST_FONT_FALLBACK=<file.otf>.")
        endif()

        # The three text paths agree (advances, kerned widths) and Exact turns
        # exactly. CPU only; needs the face above, else exit 77 (SKIPPED).
        vce_add_pure_test(text_paths_test draw/canvas.cc text/text_canvas.cc)
        target_link_libraries(text_paths_test PRIVATE font_core font_gpu)
        target_compile_definitions(text_paths_test PRIVATE TEXT_PATHS_FONT="${VCE_TEST_FONT}")
        if(BUILD_TESTING)
            set_tests_properties(text_paths_test PROPERTIES SKIP_RETURN_CODE 77)
        endif()

        # Pixel check of the same formulas, through the real shader and swapchain.
        # Skips (exit 77) without a headless surface, the built shaders, or the face.
        add_executable(text_edge_probe ${VCE_CORE_TESTS_DIR}/text_edge_probe.cc)
        target_include_directories(text_edge_probe PRIVATE ${VCE_CORE_INCLUDE_DIRS})
        target_compile_features(text_edge_probe PRIVATE cxx_std_17)
        target_compile_definitions(text_edge_probe PRIVATE
            TEXT_EDGE_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/"
            TEXT_EDGE_FONT="${VCE_TEST_FONT}")
        target_link_libraries(text_edge_probe PRIVATE vk_canvas_text)
        if(MSVC)
            target_compile_options(text_edge_probe PRIVATE /W3 /utf-8)
        else()
            target_compile_options(text_edge_probe PRIVATE -Wall -Wextra)
        endif()

        # 16-bit coverage atlas (R16_UNORM) through the real sampler: same text via an 8-bit and a 16-bit atlas.
        add_executable(text_r16_probe ${VCE_CORE_TESTS_DIR}/text_r16_probe.cc ${VCE_CORE_TESTS_DIR}/x11_probe_surface.cc)
        find_package(X11 QUIET)  # optional: a surface for drivers without VK_EXT_headless_surface (NVIDIA)
        if(X11_FOUND)
            set_source_files_properties(${VCE_CORE_TESTS_DIR}/x11_probe_surface.cc PROPERTIES COMPILE_DEFINITIONS "VCE_HAVE_X11;VK_USE_PLATFORM_XLIB_KHR")
            target_include_directories(text_r16_probe SYSTEM PRIVATE ${X11_INCLUDE_DIR})
            target_link_libraries(text_r16_probe PRIVATE ${X11_X11_LIB})
        endif()
        target_include_directories(text_r16_probe PRIVATE ${VCE_CORE_INCLUDE_DIRS})
        target_compile_features(text_r16_probe PRIVATE cxx_std_17)
        target_compile_definitions(text_r16_probe PRIVATE
            TEXT_R16_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/"
            TEXT_R16_FONT="${VCE_TEST_FONT}")
        target_link_libraries(text_r16_probe PRIVATE vk_canvas_text)
        if(MSVC)
            target_compile_options(text_r16_probe PRIVATE /W3 /utf-8)
        else()
            target_compile_options(text_r16_probe PRIVATE -Wall -Wextra)
        endif()
    endif()

    # Pixel check for Canvas::rectOutline: the border has to follow the rounded
    # corners, not leave a straight line across the old sharp corner. Skips
    # (exit 77) without a headless surface or the built shape shaders.
    add_executable(shape_outline_probe ${VCE_CORE_TESTS_DIR}/shape_outline_probe.cc)
    target_include_directories(shape_outline_probe PRIVATE ${VCE_CORE_INCLUDE_DIRS})
    target_compile_features(shape_outline_probe PRIVATE cxx_std_17)
    target_compile_definitions(shape_outline_probe PRIVATE
        SHAPE_OUTLINE_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/")
    target_link_libraries(shape_outline_probe PRIVATE vk_canvas_engine)
    if(MSVC)
        target_compile_options(shape_outline_probe PRIVATE /W3 /utf-8)
    else()
        target_compile_options(shape_outline_probe PRIVATE -Wall -Wextra)
    endif()

    if(VCE_WITH_TEXT)
        # Headless smoke test for overlay curves, shapes, images, clipping,
        # rotation, text (when a font is supplied) and FrameStats. Exit 77 without
        # a headless surface or the built shaders.
        add_executable(gpu_smoke_test ${VCE_CORE_TESTS_DIR}/gpu_smoke_test.cc)
        target_include_directories(gpu_smoke_test PRIVATE ${VCE_CORE_INCLUDE_DIRS})
        target_compile_features(gpu_smoke_test PRIVATE cxx_std_17)
        target_compile_definitions(gpu_smoke_test PRIVATE
            GPU_SMOKE_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/"
            GPU_SMOKE_FONT="${VCE_TEST_FONT}")
        target_link_libraries(gpu_smoke_test PRIVATE vk_canvas_text)
        if(MSVC)
            target_compile_options(gpu_smoke_test PRIVATE /W3 /utf-8)
        else()
            target_compile_options(gpu_smoke_test PRIVATE -Wall -Wextra)
        endif()
    endif()

    # Renderer recovery paths: resize, minimize/restore, surface loss/regain
    # and repeated create/destroy. Headless, so it needs no window.
    add_executable(renderer_lifecycle_test ${VCE_CORE_TESTS_DIR}/renderer_lifecycle_test.cc)
    target_include_directories(renderer_lifecycle_test PRIVATE ${VCE_CORE_INCLUDE_DIRS})
    target_compile_features(renderer_lifecycle_test PRIVATE cxx_std_17)
    target_compile_definitions(renderer_lifecycle_test PRIVATE
        VCE_LIFECYCLE_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/")
    target_link_libraries(renderer_lifecycle_test PRIVATE vk_canvas_engine)
    if(MSVC)
        target_compile_options(renderer_lifecycle_test PRIVATE /W3 /utf-8)
    else()
        target_compile_options(renderer_lifecycle_test PRIVATE -Wall -Wextra)
    endif()

    if(BUILD_TESTING)
        set(_vce_gpu_tests shape_outline_probe renderer_lifecycle_test)
        if(VCE_WITH_TEXT)
            list(APPEND _vce_gpu_tests text_edge_probe text_r16_probe gpu_smoke_test)
        endif()
        foreach(gpu_test ${_vce_gpu_tests})
            add_test(NAME ${gpu_test} COMMAND $<TARGET_FILE:${gpu_test}>)
            set_tests_properties(${gpu_test} PROPERTIES
                LABELS gpu
                SKIP_RETURN_CODE 77)
        endforeach()
    endif()
endif()

# Feature-isolated consumers for the binary-size report. They are not part of
# CTest and are only built when the size script enables them.
if(VCE_DEV_BUILD_SIZE_PROBES)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tools/size size)
endif()

# The probe executables read the SPIR-V at run time, so build the shaders
# before them (the ALL target already does; this keeps a targeted build honest).
if(VCE_DEV_BUILD_SHADERS)
    foreach(_probe text_edge_probe text_r16_probe shape_outline_probe gpu_smoke_test renderer_lifecycle_test)
        if(TARGET ${_probe})
            add_dependencies(${_probe} compile_canvas_shaders compile_canvas_compute_shaders)
            if(TARGET compile_font_shaders)
                add_dependencies(${_probe} compile_font_shaders)
            endif()
        endif()
    endforeach()
endif()

if(VCE_DEV_BUILD_PLATFORM)
    add_subdirectory(${VK_CANVAS_DIR}/platform/linux linux)
endif()

# app_shell: the Host/AppView seam and its platform host. The portable target
# links no engine target; app_shell_wayland compiles against platform/linux and
# needs the same Wayland development package as the backend above. The five
# CPU-only tests register with CTest from cmake/AppShellTests.cmake.
if(VCE_DEV_BUILD_APP_SHELL)
    add_subdirectory(${VK_CANVAS_DIR}/app_shell app_shell)
    set(APP_SHELL_DIR ${VK_CANVAS_DIR}/app_shell)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/AppShellTests.cmake)
endif()

if(VCE_DEV_BUILD_CAPTURE)
    add_subdirectory(${VK_CANVAS_DIR}/core/capture capture)
    # Capture needs no window system: render one scenario, find the PNG. Skips
    # (exit 77) without a headless surface or the built shaders.
    if(BUILD_TESTING AND CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_executable(capture_smoke_test ${VCE_CORE_TESTS_DIR}/capture_smoke_test.cc)
        target_compile_definitions(capture_smoke_test PRIVATE
            CAPTURE_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/")
        target_link_libraries(capture_smoke_test PRIVATE vk_canvas_capture)
        add_test(NAME capture_smoke_test COMMAND $<TARGET_FILE:capture_smoke_test>)
        set_tests_properties(capture_smoke_test PROPERTIES LABELS gpu SKIP_RETURN_CODE 77)
        if(VCE_DEV_BUILD_SHADERS)
            add_dependencies(capture_smoke_test compile_canvas_shaders compile_canvas_compute_shaders)
        endif()
    endif()
endif()

# ── Widget tests of ui/ (were ui/CMakeLists.txt) ─────────────────────────────
#
# CPU-only widget tests. They link the UI target (which links draw+font) but no
# renderer object; the tests exercise geometry and state transitions, not
# pixels. The loader appears on the link line only through font_gpu.
if(TARGET vk_canvas_ui AND NOT ANDROID AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    function(vce_add_ui_test name)
        add_executable(${name} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/${name}.cc)
        target_link_libraries(${name} PRIVATE vk_canvas_ui)
        target_compile_features(${name} PRIVATE cxx_std_17)
        if(MSVC)
            target_compile_options(${name} PRIVATE /W3 /utf-8)
        else()
            target_compile_options(${name} PRIVATE -Wall -Wextra)
        endif()
        if(BUILD_TESTING)
            add_test(NAME ${name} COMMAND $<TARGET_FILE:${name}>)
            set_tests_properties(${name} PROPERTIES LABELS unit)
        endif()
    endfunction()

    vce_add_ui_test(pager_test)
    vce_add_ui_test(widget_geometry_test)
    vce_add_ui_test(ui_state_test)
    vce_add_ui_test(theme_test)
    vce_add_ui_test(context_widgets_test)
    # The demo target is only built by CTest or on explicit request.
    if(TARGET vk_canvas_ui_demo)
        vce_add_ui_test(context_demo_test)
        target_link_libraries(context_demo_test PRIVATE vk_canvas_ui_demo)
    endif()
    # Counting operator new: proves the steady-state frame build does not
    # allocate after warm-up. See the test's header comment.
    vce_add_ui_test(frame_alloc_test)
endif()

# Optional seam test with the independent vk_compute library (ADR 0011). Always
# configured; a stub that skips (exit 77) unless VKC_DIR names a checkout (default: ../src-vulkan-compute-engine).
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tests/vkc_interop vkc_interop)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tests/gpu_resample gpu_resample)

# The headless benchmark scene (not a test; see tools/bench/CMakeLists.txt).
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tools/bench bench)

# ── Header self-containment ──────────────────────────────────────────────────
#
# One translation unit per public engine/UI header, each including only that
# header (by its bare name, the source-compatible form callers use). If a
# header depends on another header it does not include, this fails to compile.
# Building the `check_headers` target is the check; no test executable is
# needed. capture/ is a consumer tool, not part of the engine's public surface.
file(GLOB_RECURSE _core_headers ${VK_CANVAS_DIR}/core/*.hh)
file(GLOB_RECURSE _ui_headers ${VK_CANVAS_DIR}/ui/*.hh)
set(_engine_headers ${_core_headers} ${_ui_headers})
if(NOT VCE_WITH_TEXT)
    # text/ and ui/ include font-engine headers; shapes-only has neither.
    list(FILTER _engine_headers EXCLUDE REGEX "/(text|ui)/")
endif()
# app_shell's top-level headers only. Its os/ headers need the NDK or a platform
# SDK and stay out, exactly as the standalone app_shell dev check does.
if(VCE_DEV_BUILD_APP_SHELL)
    file(GLOB _app_shell_headers ${VK_CANVAS_DIR}/app_shell/*.hh)
    list(APPEND _engine_headers ${_app_shell_headers})
endif()
# capture/ is a tool: not public engine surface (the old tests/ exclusion has no files left here).
list(FILTER _engine_headers EXCLUDE REGEX "/(capture|tests)/")
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/header_check)
set(_core_header_sources)
foreach(_header ${_engine_headers})
    get_filename_component(_header_name "${_header}" NAME)
    string(MAKE_C_IDENTIFIER "${_header_name}" _header_id)
    set(_header_src ${CMAKE_CURRENT_BINARY_DIR}/header_check/${_header_id}.cc)
    file(GENERATE OUTPUT ${_header_src}
        CONTENT "#include \"${_header_name}\"\n")
    list(APPEND _core_header_sources ${_header_src})
endforeach()

add_library(vce_core_header_check OBJECT ${_core_header_sources})
target_link_libraries(vce_core_header_check PRIVATE vk_canvas_engine)
if(TARGET vk_canvas_text)
    target_link_libraries(vce_core_header_check PRIVATE vk_canvas_text)
endif()
if(TARGET vk_canvas_ui)
    target_link_libraries(vce_core_header_check PRIVATE vk_canvas_ui)
endif()
if(VCE_DEV_BUILD_APP_SHELL)
    # app_shell PUBLIC-carries the core module include roots (it links no engine
    # target), which is exactly what its headers need here.
    target_link_libraries(vce_core_header_check PRIVATE app_shell)
endif()
target_include_directories(vce_core_header_check PRIVATE ${VK_CANVAS_DIR}/ui/demo)
add_custom_target(check_headers DEPENDS vce_core_header_check)

# Optional libFuzzer harnesses (clang only). They are never part of CTest;
# tools/audit.sh runs them for a bounded time when enabled.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/tools/fuzz fuzz)
