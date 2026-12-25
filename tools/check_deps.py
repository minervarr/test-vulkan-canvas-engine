#!/usr/bin/env python3
"""Enforce the layer rules and the source inventory for vk_canvas.

This is intentionally a source-level check, not a compiler. It catches the
mistakes that erode auditability fastest:

  * any include or CMake link that is not an edge of LAYER_GRAPH / TARGET_LINK_RULES
    (the whole layering, for core, ui, app_shell, platform and every consumer);
  * the shape layers (geom ... draw) including a font-engine header, or draw
    linking a font target: text is its own layer, vk_canvas_text, which may
    include draw and gpu but is never included by them;
  * a core file including a platform SDK or an unported prototype;
  * a .cc file under core/ that no module target compiles, or a stale entry.

Split layout: this script lives in test-vulkan-canvas-engine/tools; the engine is the sibling
src-vulkan-canvas-engine (argument 1, else $VK_CANVAS_DIR, else ../src-vulkan-canvas-engine). The test sources
(tests/core, tests/ui, tests/app_shell, tools/*) belong to the same layers as before.
Exit status is non-zero on the first failing category, with every finding
printed.
"""

from __future__ import annotations

import os
import re
import sys
from pathlib import Path

TESTS = Path(__file__).resolve().parents[1]          # test-vulkan-canvas-engine
ROOT = Path((sys.argv[1] if len(sys.argv) > 1 else None) or os.environ.get("VK_CANVAS_DIR")
            or TESTS.parent / "src-vulkan-canvas-engine").resolve()   # src-vulkan-canvas-engine
# test directory -> layer (they were core/tests, ui/tests, app_shell/tests, app_shell/dev, dev/)
TEST_LAYER_DIRS = (("tests/core", "core_tests"), ("tests/ui", "ui_tests"),
                   ("tests/app_shell", "app_shell_tests"),
                   ("tools/app_shell_dev", "app_shell_dev"), ("tools/bench", "dev"),
                   ("tools/fuzz", "dev"), ("tools/size", "dev"), ("tests/vkc_interop", "dev"))


def rel_of(path: Path) -> str:
    for base in (ROOT, TESTS):
        try:
            return path.relative_to(base).as_posix()
        except ValueError:
            pass
    return path.as_posix()


CORE = ROOT / "core"
WIP = ROOT / "wip"
UI = ROOT / "ui"
APP_SHELL = ROOT / "app_shell"
PLATFORM = ROOT / "platform"

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+[<"]([^">]+)[">]', re.MULTILINE)
MODULE_RE = re.compile(
    r"add_library\s*\(\s*(vk_canvas_(?:base|draw|text|gpu)|vce_(?:color|geom|paint))\s+STATIC(.*?)\)", re.S
)
UI_MODULE_RE = re.compile(
    r"add_library\s*\(\s*vk_canvas_ui\s+STATIC(.*?)\)", re.S
)
UI_DEMO_RE = re.compile(
    r"add_library\s*\(\s*vk_canvas_ui_demo\s+STATIC(.*?)\)", re.S
)

# Physical module -> the CMake target that owns it. base also owns input/ and
# layout/: they are separate directories to keep the dependency arrows honest,
# but one archive because every consumer needs the value types anyway.
MODULES = {
    "geom": ("geom",),
    "color": ("color",),
    "paint": ("paint",),
    "base": ("base", "input", "layout"),
    "draw": ("draw",),
    "text": ("text",),
    "gpu": ("gpu",),
}
TARGET_BY_MODULE = {
    "geom": "vce_geom",
    "color": "vce_color",
    "paint": "vce_paint",
    "base": "vk_canvas_base",
    "draw": "vk_canvas_draw",
    "text": "vk_canvas_text",
    "gpu": "vk_canvas_gpu",
}

# THE LAYER GRAPH. One table, every layer of the repository, every include edge
# that is allowed. Dependencies point downward only; an include that is not in
# the row of the including layer is an error, whichever directory it lives in
# (core modules, ui, app_shell, platform backends, and the consumers of the
# engine: capture, tests, demo, dev probes). The layers are the target table of
# docs/REFACTOR_ROADMAP.tex plus the three directories that share `vk_canvas_base`:
#
#   geom, color             bottom: CPU values, include nothing of ours
#   paint                   on geom + color
#   base, input, layout     `vk_canvas_base`: value types, input, layout math
#   draw                    `vk_canvas_draw`: shapes/images/clip, no text, no GPU
#   gpu                     `vk_canvas_gpu`: Renderer; knows no font type
#   text                    `vk_canvas_text`: on draw AND gpu (atlas pass hook)
#   ui                      `vk_canvas_ui`: on draw + text, never gpu
#   app_shell               portable shell: base/input/layout/color only
#   app_shell_os            platform hosts: shell + engine + platform backends
#   platform_*              backends: engine up to gpu, never text/ui/app_shell
#   capture, core_tests, ui_demo, ui_tests, app_shell_tests, app_shell_dev, dev
#                           consumers: they may use what they exercise
_VALUES = {"geom", "color"}
_BASE = _VALUES | {"base"}
_ENGINE = _VALUES | {"paint", "base", "input", "layout", "draw", "gpu"}
LAYER_GRAPH = {
    "geom": set(),
    "color": set(),
    "paint": {"geom", "color"},
    "base": {"geom", "color"},
    "input": _BASE,
    "layout": _BASE,
    "draw": _VALUES | {"paint", "base"},
    "gpu": _VALUES | {"paint", "base", "draw"},
    "text": _VALUES | {"paint", "base", "draw", "gpu"},
    "ui": _VALUES | {"paint", "base", "input", "layout", "draw", "text"},
    "app_shell": _BASE | {"input", "layout"},
    "app_shell_os": _ENGINE | {"app_shell", "platform_android", "platform_linux",
                               "platform_windows"},
    "platform_android": set(_ENGINE),
    "platform_linux": set(_ENGINE),
    "platform_windows": set(_ENGINE),
    "capture": _VALUES | {"base", "draw", "gpu"},
    "core_tests": _ENGINE | {"text", "capture"},
    "ui_demo": _VALUES | {"paint", "base", "input", "layout", "draw", "text", "ui"},
    "ui_tests": _VALUES | {"paint", "base", "input", "layout", "draw", "text", "ui",
                           "ui_demo", "core_tests"},
    "app_shell_tests": _BASE | {"input", "layout", "app_shell"},
    "app_shell_dev": _BASE | {"input", "layout", "app_shell"},
    "dev": _ENGINE | {"text", "ui", "capture"},
}
# The core module directories (the first path component under core/ that is a
# library layer). Derived from the graph so there is no second list to drift.
CORE_LAYERS = ("geom", "color", "paint", "base", "input", "layout", "draw", "gpu", "text")
ALLOWED_LAYERS = {m: LAYER_GRAPH[m] | {m} for m in CORE_LAYERS}

# Layers that must not include a font-engine header. The atlas pipeline lives in
# vk_canvas_text (a RenderPassHook, gpu/renderer_vk.hh), so gpu is font-free too.
FONT_FREE_LAYERS = {"geom", "color", "paint", "base", "input", "layout", "draw", "gpu"}
# The font engine is a separate repository. FONT_ENGINE_DIR (environment, same
# name as the CMake variable) points at it; the default is the sibling checkout
# next to this repository. Absent => the font-header rule below is skipped, as
# for a shapes-only (VCE_WITH_TEXT=OFF) tree.
FONT_ENGINE_DIR = Path(os.environ.get("FONT_ENGINE_DIR")
                       or ROOT.parent / "src-vulkan-font-engine").resolve()
FONT_ENGINE_CORE = FONT_ENGINE_DIR / "core"

# THE TARGET GRAPH. Every CMake target of the libraries and hosts, and the
# project targets it may link (system libraries such as Vulkan::Vulkan, android,
# log, wayland are not project targets and are ignored). The set is exact: a
# missing link is an error too, so the CMake and this table cannot drift.
TARGET_LINK_RULES = {
    "vce_geom": set(),
    "vce_color": set(),
    "vce_paint": {"vce_geom", "vce_color"},
    "vk_canvas_base": {"vce_color", "vce_geom"},
    "vk_canvas_draw": {"vk_canvas_base", "vce_paint"},
    "vk_canvas_gpu": {"vk_canvas_draw", "vk_canvas_base", "img_decode_kit"},
    "vk_canvas_text": {"vk_canvas_draw", "vk_canvas_gpu", "font_core", "font_gpu"},
    "vk_canvas_engine": {"vk_canvas_base", "vk_canvas_draw", "vk_canvas_gpu"},
    "vk_canvas_ui": {"vk_canvas_text", "vk_canvas_draw", "vk_canvas_base"},
    "vk_canvas_ui_demo": {"vk_canvas_ui"},
    "vk_canvas_capture": {"vk_canvas_engine"},
    "vk_canvas_wayland": {"vk_canvas_engine"},
    "app_shell_win32": {"app_shell"},
    "app_shell_android": {"app_shell"},
    "app_shell_wayland": {"app_shell"},
}
# Targets that must NOT appear on a draw/base link line, spelled out so the
# message names the mistake.
FONT_TARGETS = {"vk_font_core", "font_core", "font_gpu", "vk_canvas_text"}
# A token on a link line is a project target (and so checked) when it has one of
# these prefixes; everything else is a system library or a generator expression.
PROJECT_TARGET_PREFIXES = ("vk_canvas_", "vce_", "font_", "vk_font", "img_decode_kit", "app_shell")
# CMake files that define the targets above.
TARGET_CMAKE_FILES = (
    "core/CMakeLists.txt", "ui/CMakeLists.txt", "app_shell/CMakeLists.txt",
    "core/capture/CMakeLists.txt", "platform/linux/CMakeLists.txt",
)
LINK_RE = re.compile(r"target_link_libraries\s*\(\s*(%s)\s+(.*?)\)" % "|".join(
    sorted(TARGET_LINK_RULES, key=len, reverse=True)), re.S)

# Platform SDK headers that must never appear in the portable engine. Vulkan
# itself is allowed (the seam and the renderer need it); the platform-specific
# Vulkan headers are not.
PLATFORM_PREFIXES = (
    "android/",
    "jni.h",
    "windows.h",
    "winsock",
    "shellapi.h",
    "wayland-client.h",
    "wayland-cursor.h",
    "wayland-server",
    "xkbcommon/",
    "vulkan/vulkan_android.h",
    "vulkan/vulkan_win32.h",
    "vulkan/vulkan_wayland.h",
    "vulkan/vulkan_xlib.h",
    "vulkan/vulkan_xcb.h",
    "vulkan/vulkan_metal.h",
    "vulkan/vulkan_macos.h",
)

# Two deliberate, guarded exceptions. Both are seam code that the renderer's
# Android camera path needs; Phase 1 moves the camera half into a private
# source file. Add an entry here only with a comment explaining why.
ALLOWED_CORE_PLATFORM = {
    "vce_log.hh": {"android/log.h"},
    "renderer_vk.hh": {"android/hardware_buffer.h", "vulkan/vulkan_android.h"},
}

WIP_HEADERS = {
    "archive.hh",
}

UI_FORBIDDEN = {
    "renderer.hh",
    "renderer_impl.hh",
    "overlay.hh",
    "image_layer.hh",
    "platform.hh",
    "headless.hh",
    "art_texture.hh",
    "output_target.hh",
    "vk_check.hh",
}

# app_shell/host.hh is the seam: it exposes HWND under _WIN32 and JavaVM under
# Android, so those two guarded platform includes are part of the contract.
# app_paths.cc is the DESKTOP implementation of exeDir()/stateDir(): Windows
# answers it with GetModuleFileNameW, so the guarded <windows.h> is the point of
# that file, not a leak. Every other portable app_shell file must be free of
# platform SDK headers.
APP_SHELL_PLATFORM_EXCEPTIONS = {
    "host.hh": {"windows.h", "jni.h"},
    "app_paths.cc": {"windows.h"},
}


def repo_files(directory: Path, suffixes: tuple[str, ...]) -> list[Path]:
    if not directory.is_dir():
        return []
    return sorted(
        p for p in directory.rglob("*")
        if p.is_file() and p.suffix in suffixes
    )


def includes_of(path: Path) -> list[str]:
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    return INCLUDE_RE.findall(text)


def is_platform_include(name: str) -> bool:
    return any(name == p or name.startswith(p) for p in PLATFORM_PREFIXES)


def module_of_path(path: Path) -> str | None:
    """Return the module directory a core source/header lives in."""
    try:
        parts = path.relative_to(CORE).parts
    except ValueError:
        return None
    if not parts:
        return None
    return parts[0] if parts[0] in ALLOWED_LAYERS else None


def font_engine_headers() -> set[str]:
    """Header names owned by the font engine, minus any name our own core also
    defines (the framework logs through vce_log.hh, the engine through its own log.hh)."""
    ours = {p.name for d in ALLOWED_LAYERS for p in repo_files(CORE / d, (".hh",))}
    if not FONT_ENGINE_CORE.is_dir():
        print(f"check_deps: font engine not found at {FONT_ENGINE_DIR} "
              "(set FONT_ENGINE_DIR); skipping the font-header rule", file=sys.stderr)
        return set()
    return {p.name for p in repo_files(FONT_ENGINE_CORE, (".hh",))} - ours


def check_module_includes(errors: list[str]) -> None:
    font_headers = font_engine_headers()
    engine_files = repo_files(CORE, (".hh", ".cc"))
    for path in engine_files:
        rel = rel_of(path)
        # capture/ and tests/ are consumers of the engine, not layers.
        top = path.relative_to(CORE).parts[0]
        if top in ("capture", "tests"):
            continue

        layer = module_of_path(path)
        if layer is None:
            errors.append(f"{rel}: source is not inside a module directory")
            continue

        allowed_platform = ALLOWED_CORE_PLATFORM.get(path.name, set())
        for inc in includes_of(path):
            if is_platform_include(inc) and inc not in allowed_platform:
                errors.append(f"{rel}: platform SDK include <{inc}>")
            if inc in WIP_HEADERS or inc.startswith("wip/"):
                errors.append(f"{rel}: includes unported prototype {inc!r}")
            if inc.startswith("ui/"):
                errors.append(f"{rel}: core must not include the ui layer ({inc!r})")

            if layer in FONT_FREE_LAYERS and Path(inc).name in font_headers:
                errors.append(
                    f"{rel}: {layer} must not include a font-engine header "
                    f"({inc!r}); text belongs to vk_canvas_text"
                )


# Public headers a consumer includes without wanting Vulkan: the Renderer and
# the platform seam. Raw handles live in renderer_vk.hh.
VULKAN_FREE_HEADERS = ("renderer.hh", "platform.hh")


def check_public_headers_and_log(errors: list[str]) -> None:
    for name in VULKAN_FREE_HEADERS:
        path = CORE / "gpu" / name
        for inc in includes_of(path):
            if inc.startswith("vulkan/") or inc == "vulkan.h" or inc.startswith("android/"):
                errors.append(
                    f"core/gpu/{name}: public header must be Vulkan-free ({inc!r}); "
                    "put raw-handle interop in renderer_vk.hh")
    # The font engine keeps its own log.hh (VFE_* macros) because it is a
    # separate repository. The framework's is vce_log.hh; including "log.hh"
    # would resolve to whichever include path comes first.
    for directory in (CORE, UI, APP_SHELL, PLATFORM):
        for path in repo_files(directory, (".hh", ".cc")):
            if any(Path(i).name == "log.hh" for i in includes_of(path)):
                errors.append(f"{rel_of(path)}: includes the "
                              "font engine's log.hh; use vce_log.hh")


def check_ui_includes(errors: list[str]) -> None:
    if not UI.is_dir():
        return
    for path in repo_files(UI, (".hh", ".cc")):
        rel = rel_of(path)
        for inc in includes_of(path):
            if inc in UI_FORBIDDEN or inc.startswith("platform/"):
                errors.append(
                    f"{rel}: ui must not include the GPU/platform layer ({inc!r})"
                )
            if inc.startswith("vulkan/") or inc == "vulkan.h":
                errors.append(
                    f"{rel}: ui must not include Vulkan ({inc!r})"
                )
            if is_platform_include(inc):
                errors.append(
                    f"{rel}: ui must not include a platform SDK header ({inc!r})"
                )


def check_app_shell_includes(errors: list[str]) -> None:
    """The shell's portable half stays above base/input/layout; os/ hosts may
    use platform SDKs and the vk platform/gpu headers, but never ui/."""
    if not APP_SHELL.is_dir():
        errors.append("app_shell/ is missing")
        return
    for path in repo_files(APP_SHELL, (".hh", ".cc")):
        rel = path.relative_to(APP_SHELL).as_posix()
        in_os = rel.startswith("os/")
        allowed_platform = APP_SHELL_PLATFORM_EXCEPTIONS.get(path.name, set())
        for inc in includes_of(path):
            if inc.startswith("ui/"):
                errors.append(
                    f"app_shell/{rel}: must not include the ui layer ({inc!r})"
                )
            if inc.startswith("wip/"):
                errors.append(
                    f"app_shell/{rel}: includes unported prototype {inc!r}"
                )
            if in_os:
                continue
            if is_platform_include(inc) and inc not in allowed_platform:
                errors.append(
                    f"app_shell/{rel}: platform SDK include <{inc}>"
                )
            if Path(inc).name in UI_FORBIDDEN or inc.startswith("vulkan"):
                errors.append(
                    f"app_shell/{rel}: portable shell must not include "
                    f"GPU/Vulkan ({inc!r})"
                )


def check_engine_to_app_shell(errors: list[str]) -> None:
    """The shell sits above the engine. Nothing under core/, ui/ or platform/
    may include one of its headers."""
    if not APP_SHELL.is_dir():
        return
    app_headers = {p.name for p in APP_SHELL.rglob("*.hh")}
    for directory in (CORE, UI, PLATFORM):
        for path in repo_files(directory, (".hh", ".cc")):
            rel = rel_of(path)
            for inc in includes_of(path):
                if Path(inc).name in app_headers:
                    errors.append(
                        f"{rel}: must not include app_shell ({inc!r})"
                    )


def check_app_shell_inventory(errors: list[str]) -> int:
    """Every compiled shell source must be named in app_shell/CMakeLists.txt.
    tests/ and dev/ are consumers of the shell, not shell sources."""
    cmake = APP_SHELL / "CMakeLists.txt"
    if not cmake.is_file():
        errors.append("app_shell/CMakeLists.txt is missing")
        return 0
    text = cmake.read_text(encoding="utf-8", errors="replace")
    compiled = 0
    for path in repo_files(APP_SHELL, (".cc",)):
        rel = path.relative_to(APP_SHELL).as_posix()
        if rel.startswith(("tests/", "dev/")):
            continue
        compiled += 1
        if rel not in text:
            errors.append(f"app_shell/{rel}: not in app_shell/CMakeLists.txt")
    return compiled


def check_core_inventory(errors: list[str]) -> int:
    cmake = CORE / "CMakeLists.txt"
    if not cmake.is_file():
        errors.append("core/CMakeLists.txt is missing")
        return 0
    text = cmake.read_text(encoding="utf-8", errors="replace")

    listed: dict[str, set[str]] = {}
    for target, body in MODULE_RE.findall(text):
        module = next(m for m, t in TARGET_BY_MODULE.items() if t == target)
        sources = {
            token.strip()
            for token in body.split()
            if token.strip().endswith(".cc")
        }
        listed[module] = sources

    # Sources added conditionally (VCE_WITH_TEXT) through target_sources().
    for target, body in re.findall(
            r"target_sources\s*\(\s*(\w+)\s+PRIVATE\s+(.*?)\)", text, re.S):
        for module, t in TARGET_BY_MODULE.items():
            if t == target and module in listed:
                listed[module] |= {tok for tok in body.split() if tok.endswith(".cc")}

    for module, target in TARGET_BY_MODULE.items():
        if module not in listed:
            errors.append(f"core/CMakeLists.txt: {target} source list not found")
            continue
        actual = {
            p.relative_to(CORE).as_posix()
            for directory in MODULES[module]
            for p in (CORE / directory).glob("*.cc")
        }
        for name in sorted(actual - listed[module]):
            errors.append(f"core/{name}: not in {target} source list")
        for name in sorted(listed[module] - actual):
            errors.append(f"core/{name}: listed in {target} but missing on disk")

    # A file must belong to exactly one target.
    seen: dict[str, str] = {}
    for module, sources in listed.items():
        for name in sources:
            if name in seen:
                errors.append(
                    f"core/{name}: compiled by both {seen[name]} and "
                    f"{TARGET_BY_MODULE[module]}"
                )
            seen[name] = TARGET_BY_MODULE[module]

    # No stray .cc at core/ root: everything belongs to a module.
    for path in CORE.glob("*.cc"):
        errors.append(
            f"core/{path.name}: not inside a module directory (move it to "
            f"base/, draw/ or gpu/)"
        )

    # Nothing under wip/ may be compiled by any target.
    for cm in repo_files(ROOT, (".txt", ".cmake")):
        if cm.name != "CMakeLists.txt" and cm.suffix != ".cmake":
            continue
        text = cm.read_text(encoding="utf-8", errors="replace")
        for token in re.findall(r"[^\s()]+", text):
            if token.startswith("wip/") and token.endswith((".cc", ".c")):
                errors.append(f"{rel_of(cm)}: compiles {token}")

    return sum(len(s) for s in listed.values())


def check_target_links(errors: list[str]) -> None:
    """Every library/host target links exactly the project targets its row of
    TARGET_LINK_RULES allows. System libraries are ignored."""
    linked: dict[str, set[str]] = {}
    for rel in TARGET_CMAKE_FILES:
        path = ROOT / rel
        if not path.is_file():
            continue
        blob = path.read_text(encoding="utf-8", errors="replace")
        for target, body in LINK_RE.findall(blob):
            linked.setdefault(target, set()).update(
                tok for tok in body.split()
                if tok not in ("PUBLIC", "PRIVATE", "INTERFACE")
                and tok.startswith(PROJECT_TARGET_PREFIXES)
            )
    for target, allowed in TARGET_LINK_RULES.items():
        if target not in linked:
            # Optional targets (text/ui/hosts) are defined only in some
            # configurations, but the text is still on disk: check it.
            if allowed and any(
                    f"add_library({target}" in (ROOT / r).read_text(
                        encoding="utf-8", errors="replace")
                    for r in TARGET_CMAKE_FILES if (ROOT / r).is_file()):
                errors.append(f"no target_link_libraries for {target} "
                              f"(must link {sorted(allowed)})")
            continue
        for extra in sorted(linked[target] - allowed):
            hint = " (draw is font-free)" if target == "vk_canvas_draw" and extra in FONT_TARGETS else ""
            errors.append(
                f"{target} must not link {extra}{hint} (allowed: {sorted(allowed) or 'nothing'})")
        for missing in sorted(allowed - linked[target]):
            errors.append(f"{target} must link {missing}")
    ui_text = (UI / "CMakeLists.txt")
    if ui_text.is_file():
        for bad in sorted(linked.get("vk_canvas_ui", set()) & {"vk_canvas_gpu", "font_gpu"}):
            errors.append(f"vk_canvas_ui must not link {bad} directly")


def layer_of(path: Path) -> str | None:
    """The layer of LAYER_GRAPH a repository file belongs to (None: not a layer,
    for example wip/ or first_party/)."""
    for sub, layer in TEST_LAYER_DIRS:
        try:
            path.relative_to(TESTS / sub)
            return layer
        except ValueError:
            pass
    try:
        parts = path.relative_to(ROOT).parts
    except ValueError:
        return None
    top = parts[0]
    if top == "core" and len(parts) > 2:
        if parts[1] in CORE_LAYERS:
            return parts[1]
        return {"tests": "core_tests", "capture": "capture"}.get(parts[1])
    if top == "ui" and len(parts) > 2:
        return {"tests": "ui_tests", "demo": "ui_demo"}.get(parts[1], "ui")
    if top == "ui":
        return "ui"
    if top == "app_shell":
        sub = parts[1] if len(parts) > 2 else ""
        return {"os": "app_shell_os", "tests": "app_shell_tests",
                "dev": "app_shell_dev"}.get(sub, "app_shell")
    if top == "platform" and len(parts) > 2:
        return f"platform_{parts[1]}" if f"platform_{parts[1]}" in LAYER_GRAPH else None
    if top == "dev":
        return "dev"
    return None


def check_layer_graph(errors: list[str]) -> int:
    """Every include of ours, in every layer, must be an edge of LAYER_GRAPH."""
    files = [(p, layer_of(p)) for d in (CORE, UI, APP_SHELL, PLATFORM,
                                       *[TESTS / sub for sub, _ in TEST_LAYER_DIRS])
             for p in repo_files(d, (".hh", ".cc", ".h"))]
    files = [(p, l) for p, l in files if l is not None]
    owners: dict[str, set[str]] = {}
    for p, l in files:
        if p.suffix in (".hh", ".h"):
            owners.setdefault(p.name, set()).add(l)
    for layer in LAYER_GRAPH:
        for dep in LAYER_GRAPH[layer]:
            if dep not in LAYER_GRAPH:
                errors.append(f"check_deps: LAYER_GRAPH[{layer}] names unknown layer {dep}")
    edges = 0
    for path, layer in files:
        rel = rel_of(path)
        allowed = LAYER_GRAPH[layer] | {layer}
        for inc in includes_of(path):
            owner = owners.get(Path(inc).name)
            if not owner:
                continue
            edges += 1
            if owner & allowed:
                continue
            errors.append(
                f"{rel}: layer {layer} must not include {sorted(owner)} ({inc!r}); "
                f"allowed: {sorted(LAYER_GRAPH[layer])}")
    return edges


def check_ui_inventory(errors: list[str]) -> int:
    cmake = UI / "CMakeLists.txt"
    if not UI.is_dir():
        return 0
    if not cmake.is_file():
        errors.append("ui/CMakeLists.txt is missing")
        return 0
    text = cmake.read_text(encoding="utf-8", errors="replace")
    match = UI_MODULE_RE.search(text)
    if not match:
        errors.append("ui/CMakeLists.txt: vk_canvas_ui source list not found")
        return 0

    listed = {
        token.strip()
        for token in match.group(1).split()
        if token.strip().endswith(".cc")
    }
    # demo/ is a separate consumer target, not part of the toolkit archive.
    actual = {
        p.relative_to(UI).as_posix()
        for p in repo_files(UI, (".cc",))
        if p.relative_to(UI).parts[0] not in ("tests", "demo")
    }
    for name in sorted(actual - listed):
        errors.append(f"ui/{name}: not in vk_canvas_ui source list")
    for name in sorted(listed - actual):
        errors.append(f"ui/{name}: listed in CMake but missing on disk")

    demo_match = UI_DEMO_RE.search(text)
    demo_actual = {
        p.relative_to(UI).as_posix()
        for p in repo_files(UI / "demo", (".cc",))
    }
    if demo_actual and not demo_match:
        errors.append("ui/CMakeLists.txt: vk_canvas_ui_demo source list not found")
    elif demo_match:
        demo_listed = {
            token.strip()
            for token in demo_match.group(1).split()
            if token.strip().endswith(".cc")
        }
        for name in sorted(demo_actual - demo_listed):
            errors.append(f"ui/{name}: not in vk_canvas_ui_demo source list")
        for name in sorted(demo_listed - demo_actual):
            errors.append(f"ui/{name}: listed in vk_canvas_ui_demo but missing on disk")
    return len(actual) + len(demo_actual)


def main() -> int:
    errors: list[str] = []
    check_module_includes(errors)
    check_ui_includes(errors)
    check_public_headers_and_log(errors)
    check_app_shell_includes(errors)
    check_engine_to_app_shell(errors)
    engine_compiled = check_core_inventory(errors)
    check_layer_graph(errors)
    check_target_links(errors)
    engine_compiled += check_ui_inventory(errors)
    shell_compiled = check_app_shell_inventory(errors)

    if errors:
        print("check_deps: FAILED", file=sys.stderr)
        for error in errors:
            print(f"  - {error}", file=sys.stderr)
        return 1

    core_files = len(repo_files(CORE, (".hh", ".cc")))
    ui_files = len(repo_files(UI, (".hh", ".cc")))
    app_shell_files = len(repo_files(APP_SHELL, (".hh", ".cc")))
    print(
        f"check_deps: ok ({core_files} core + {ui_files} ui + "
        f"{app_shell_files} app_shell files, {engine_compiled} engine + "
        f"{shell_compiled} shell compiled sources)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
