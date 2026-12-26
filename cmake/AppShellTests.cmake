# The four+one CPU-only app_shell tests (were app_shell/CMakeLists.txt). Included by the top-level
# CMakeLists.txt and by tools/app_shell_dev/CMakeLists.txt. Needs APP_SHELL_DIR (the engine's app_shell/)
# and VK_CANVAS_DIR (the engine repository, src-vulkan-canvas-engine).
#
# Debug-only, plain assert(), no framework — the convention this whole family of
# repositories uses. They COMPILE the sources rather than linking app_shell, so
# a test can never quietly start depending on Vulkan; ui_metrics_test is the one
# that needs an include path at all, for layout.hh and the generated floor.
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT ANDROID)
    set(_as_tests ${CMAKE_CURRENT_LIST_DIR}/../tests/app_shell)
    add_executable(ui_metrics_test ${_as_tests}/ui_metrics_test.cc ${APP_SHELL_DIR}/ui_metrics.cc
        ${VK_CANVAS_DIR}/core/layout/type_scale.cc)
    target_include_directories(ui_metrics_test PRIVATE
        ${APP_SHELL_DIR}
        ${VK_CANVAS_DIR}/core/base
        ${VK_CANVAS_DIR}/core/color
        ${VK_CANVAS_DIR}/core/geom
        ${VK_CANVAS_DIR}/core/paint
        ${VK_CANVAS_DIR}/core/input
        ${VK_CANVAS_DIR}/core/layout
        ${VK_CANVAS_DIR}/core/draw
        ${VK_CANVAS_DIR}/core/gpu)

    add_executable(ui_orientation_test ${_as_tests}/ui_orientation_test.cc ${APP_SHELL_DIR}/ui_orientation.cc)
    target_include_directories(ui_orientation_test PRIVATE ${APP_SHELL_DIR})

    # Pure conversion, so it needs no NDK and no JNI header — which is exactly
    # why the JNI types are kept out of utf16_utf8.hh. The surrogate-pair cases
    # are the ones that matter and they are unreachable from a desktop app, so
    # this test is the only thing that ever exercises them here.
    add_executable(utf16_utf8_test ${_as_tests}/utf16_utf8_test.cc ${APP_SHELL_DIR}/utf16_utf8.cc)
    target_include_directories(utf16_utf8_test PRIVATE ${APP_SHELL_DIR})

    # The Lean model (lean/CanvasProofs.lean) against utf16_utf8.cc, and the exact-size to_utf8 against the
    # version before it (utf16_utf8_reference.cc is a verbatim copy of the old source).
    add_executable(utf16_math_test ${_as_tests}/utf16_math_test.cc ${APP_SHELL_DIR}/utf16_utf8.cc
        ${_as_tests}/utf16_utf8_reference.cc)
    target_include_directories(utf16_math_test PRIVATE ${APP_SHELL_DIR})
    # not a test: throughput of the optimised to_utf8
    add_executable(utf16_bench EXCLUDE_FROM_ALL ${_as_tests}/utf16_bench.cc ${APP_SHELL_DIR}/utf16_utf8.cc
        ${_as_tests}/utf16_utf8_reference.cc)
    target_include_directories(utf16_bench PRIVATE ${APP_SHELL_DIR})
    target_compile_options(utf16_bench PRIVATE -O2)

    # Header-only: the Android host cannot be compiled into a desktop test,
    # and the highlight rule is the part that has to be asserted anyway.
    add_executable(touch_hover_test ${_as_tests}/touch_hover_test.cc)
    target_include_directories(touch_hover_test PRIVATE ${APP_SHELL_DIR})

    # Pure state machine (no host, no Vulkan): the on-demand frame contract.
    add_executable(frame_scheduler_test ${_as_tests}/frame_scheduler_test.cc)
    target_include_directories(frame_scheduler_test PRIVATE ${APP_SHELL_DIR})

    if(BUILD_TESTING)
        foreach(_test ui_metrics_test ui_orientation_test utf16_utf8_test utf16_math_test touch_hover_test
                      frame_scheduler_test)
            add_test(NAME ${_test} COMMAND $<TARGET_FILE:${_test}>)
            set_tests_properties(${_test} PROPERTIES LABELS unit)
        endforeach()
    endif()
endif()
