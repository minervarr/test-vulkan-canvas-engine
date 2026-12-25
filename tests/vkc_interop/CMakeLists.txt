# vk_canvas <-> vk_compute seam test (docs/decisions/0011). vk_compute is NOT a
# dependency of vk_canvas and never a submodule: this directory only builds the
# test, and only does real work when VKC_DIR points at a vk_compute checkout.
# Without it the executable is a stub that exits 77 (skipped).
#
#   cmake -S test-vulkan-canvas-engine -B build -DVKC_DIR=/path/to/src-vulkan-compute-engine
#
# VKC_DIR defaults to the sibling src-vulkan-compute-engine (the top-level CMakeLists.txt sets it).

set(VKC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../src-vulkan-compute-engine" CACHE PATH
    "vk_compute checkout (src-vulkan-compute-engine; optional, the interop test skips without it)")
if(EXISTS "${VKC_DIR}/cmake/vk_compute_optional.cmake")
    include("${VKC_DIR}/cmake/vk_compute_optional.cmake")
endif()
if(NOT COMMAND vkc_use_optional)
    function(vkc_use_optional out)
        set(${out} OFF PARENT_SCOPE)
    endfunction()
    function(vkc_link_optional)
    endfunction()
endif()
vkc_use_optional(VKC_FOUND DIR "${VKC_DIR}")

add_executable(vkc_interop_test vkc_interop_test.cc)
target_compile_features(vkc_interop_test PRIVATE cxx_std_17)
target_compile_definitions(vkc_interop_test PRIVATE
    VKC_INTEROP_ASSET_ROOT="${CMAKE_BINARY_DIR}/assets/")
target_link_libraries(vkc_interop_test PRIVATE vk_canvas_engine)
vkc_link_optional(vkc_interop_test)
if(VCE_DEV_BUILD_SHADERS)
    add_dependencies(vkc_interop_test compile_canvas_shaders compile_canvas_compute_shaders)
endif()
if(BUILD_TESTING)
    add_test(NAME vkc_interop_test COMMAND $<TARGET_FILE:vkc_interop_test>)
    set_tests_properties(vkc_interop_test PROPERTIES LABELS gpu SKIP_RETURN_CODE 77)
endif()
