#!/usr/bin/env bash
# One command for the foundation checks:
#   source inventory + layer rules, header self-containment, every unit test,
#   and (Phase 3) validation, sanitizer, soak and fuzz stages.
#
# Build trees are reused, never deleted. Override them with VK_BUILD_DIR. The
# script is safe to run from any working directory.
#
# Stage switches (defaults run everything the machine supports):
#   VK_AUDIT_VALIDATION=0     skip the VK_LAYER_KHRONOS_validation build
#   VK_AUDIT_SANITIZE=0       skip the ASan+UBSan build
#   VK_AUDIT_SOAK=0           skip repeated lifecycle/smoke runs
#   VK_AUDIT_FUZZ_SECONDS=0   skip libFuzzer
#   VK_AUDIT_SIZE=0           skip the Release per-feature size report
set -euo pipefail

# VK_DIR is this repository (test-vulkan-canvas-engine); the engine is the sibling src-vulkan-canvas-engine.
VK_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export VK_CANVAS_DIR="${VK_CANVAS_DIR:-$VK_DIR/../src-vulkan-canvas-engine}"

VK_BUILD_DIR="${VK_BUILD_DIR:-${TMPDIR:-/tmp}/opencode/vk-dev}"
VK_VALIDATION_DIR="${VK_VALIDATION_DIR:-${VK_BUILD_DIR}-validation}"
VK_SANITIZE_DIR="${VK_SANITIZE_DIR:-${VK_BUILD_DIR}-sanitize}"
VK_FUZZ_DIR="${VK_FUZZ_DIR:-${VK_BUILD_DIR}-fuzz}"
PYTHON="${PYTHON:-python3}"

# The font engine is its own repository: FONT_ENGINE_DIR names the checkout and
# defaults to the sibling of this one. check_deps.py reads it from the
# environment; every configure below gets it as a CMake variable.
export FONT_ENGINE_DIR="${FONT_ENGINE_DIR:-$VK_DIR/../src-vulkan-font-engine}"

VK_AUDIT_VALIDATION="${VK_AUDIT_VALIDATION:-1}"
VK_AUDIT_SANITIZE="${VK_AUDIT_SANITIZE:-1}"
VK_AUDIT_SOAK="${VK_AUDIT_SOAK:-5}"
VK_AUDIT_FUZZ_SECONDS="${VK_AUDIT_FUZZ_SECONDS:-5}"
VK_AUDIT_SIZE="${VK_AUDIT_SIZE:-1}"

GPU_TESTS="text_edge_probe shape_outline_probe gpu_smoke_test renderer_lifecycle_test"

configure_vk() {
    local dir="$1"; shift
    cmake -S "$VK_DIR" -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Debug \
        -DVK_CANVAS_DIR="$VK_CANVAS_DIR" -DFONT_ENGINE_DIR="$FONT_ENGINE_DIR" "$@"
}

echo "== dependency and source inventory"
"$PYTHON" "$VK_DIR/tools/check_deps.py" "$VK_CANVAS_DIR"

echo "== vk_canvas: configure"
configure_vk "$VK_BUILD_DIR"

echo "== vk_canvas: header self-containment"
cmake --build "$VK_BUILD_DIR" --target check_headers

echo "== vk_canvas: build"
cmake --build "$VK_BUILD_DIR"

echo "== vk_canvas: tests"
ctest --test-dir "$VK_BUILD_DIR" --output-on-failure

if [ "$VK_AUDIT_SIZE" != 0 ]; then
    echo "== vk_canvas: per-feature binary size"
    "$VK_DIR/tools/size_report.sh"
fi

if [ "$VK_AUDIT_VALIDATION" != 0 ]; then
    echo "== vk_canvas: validation layer"
    validation_found=0
    for layer_dir in \
        /usr/share/vulkan/explicit_layer.d \
        /usr/local/share/vulkan/explicit_layer.d \
        "${HOME:-/nonexistent}/.local/share/vulkan/explicit_layer.d" \
        "${VULKAN_SDK:-/nonexistent}/share/vulkan/explicit_layer.d"; do
        if [ -e "$layer_dir/VkLayer_khronos_validation.json" ]; then
            validation_found=1
        fi
    done
    if [ "$validation_found" = 0 ]; then
        echo "   validation layer not installed; skipping"
    else
        configure_vk "$VK_VALIDATION_DIR" -DVCE_VK_VALIDATION=ON
        cmake --build "$VK_VALIDATION_DIR"
        for t in $GPU_TESTS; do
            set +e
            out="$("$VK_VALIDATION_DIR/core/$t" 2>&1)"
            rc=$?
            set -e
            printf '%s\n' "$out" > "$VK_VALIDATION_DIR/$t.validation.log"
            if [ "$rc" -eq 77 ]; then
                echo "   $t: skipped (77)"
                continue
            fi
            if [ "$rc" -ne 0 ]; then
                echo "   $t: FAILED (exit $rc)"
                printf '%s\n' "$out" | tail -40
                exit 1
            fi
            if printf '%s\n' "$out" | grep -Eq 'VUID-|Validation Error'; then
                echo "   $t: validation errors (see $VK_VALIDATION_DIR/$t.validation.log)"
                printf '%s\n' "$out" | grep -E 'VUID-|Validation Error' | head -20
                exit 1
            fi
            echo "   $t: clean"
        done
    fi
fi

if [ "$VK_AUDIT_SANITIZE" != 0 ]; then
    echo "== vk_canvas: address+UB sanitizer"
    configure_vk "$VK_SANITIZE_DIR" -DVCE_DEV_SANITIZE=ON
    cmake --build "$VK_SANITIZE_DIR"
    # The Vulkan loader dlcloses unused ICDs, which leaves their exit-time
    # allocations as <unknown module> frames no suppression can match. Keep
    # them mapped with a test-only dlclose no-op, preloaded after the ASan
    # runtime (which must come first in the library list).
    lsan_preload=""
    asan_lib="$(${CC:-cc} -print-file-name=libasan.so)"
    if [ -f "$asan_lib" ] && \
       ${CC:-cc} -shared -fPIC -O1 -o "$VK_SANITIZE_DIR/lsan_keep_dl.so" \
           "$VK_DIR/tools/lsan_keep_dl.c" 2>/dev/null; then
        lsan_preload="$asan_lib $VK_SANITIZE_DIR/lsan_keep_dl.so"
    else
        echo "   warning: could not build lsan_keep_dl.so; driver leaks may be reported"
    fi
    # Leak detection is on for every test: the renderer teardown (including the
    # lifecycle soak and the constructor-throw path) is what this stage exists
    # to prove, and the Mesa ICD frees its globals on this machine.
    # libdbus-1 (pulled in by the Vulkan loader/driver stack) leaks at exit;
    # tools/lsan.supp suppresses system libraries only, never framework code.
    # fast_unwind_on_malloc=0: driver frames have no frame pointers, so the
    # fast unwinder drops the libvulkan frame the suppressions match on.
    LD_PRELOAD="$lsan_preload" \
    LSAN_OPTIONS="suppressions=$VK_DIR/tools/lsan.supp:print_suppressions=0" \
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:fast_unwind_on_malloc=0 \
    UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
        ctest --test-dir "$VK_SANITIZE_DIR" --output-on-failure
fi

if [ "$VK_AUDIT_SOAK" != 0 ]; then
    echo "== vk_canvas: soak ($VK_AUDIT_SOAK repeats)"
    ctest --test-dir "$VK_BUILD_DIR" \
        -R 'renderer_lifecycle_test|gpu_smoke_test' \
        --repeat until-fail:"$VK_AUDIT_SOAK" --output-on-failure
fi

if [ "$VK_AUDIT_FUZZ_SECONDS" != 0 ]; then
    echo "== vk_canvas: fuzz ($VK_AUDIT_FUZZ_SECONDS s per target)"
    if ! command -v clang++ >/dev/null 2>&1; then
        echo "   clang++ not found; skipping"
    else
        cmake -S "$VK_DIR" -B "$VK_FUZZ_DIR" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DCMAKE_CXX_COMPILER=clang++ \
            -DVK_CANVAS_DIR="$VK_CANVAS_DIR" \
            -DFONT_ENGINE_DIR="${FONT_ENGINE_DIR:-$VK_DIR/../src-vulkan-font-engine}" \
            -DVCE_DEV_BUILD_FUZZ=ON \
            -DVCE_DEV_BUILD_SHADERS=OFF \
            -DVCE_DEV_BUILD_PLATFORM=OFF \
            -DVCE_DEV_BUILD_CAPTURE=OFF \
            -DVCE_DEV_BUILD_APP_SHELL=OFF
        cmake --build "$VK_FUZZ_DIR" --target utf8_fuzz text_buffer_fuzz html_strip_fuzz utf16_fuzz
        for f in utf8_fuzz text_buffer_fuzz html_strip_fuzz utf16_fuzz; do
            echo "   $f"
            "$VK_FUZZ_DIR/fuzz/$f" -max_total_time="$VK_AUDIT_FUZZ_SECONDS" \
                -print_final_stats=1 -rss_limit_mb=2048
        done
    fi
fi

echo "audit: ok"
