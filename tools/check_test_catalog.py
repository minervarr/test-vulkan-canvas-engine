#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Keep the test catalogue of the manual in step with the registered tests.

Usage: python3 -I tools/check_test_catalog.py [catalogue.tex]
(default catalogue: the sibling doc-vulkan-canvas-engine/manual/chapters/appendix-test-catalogue.tex)

Collects every ctest test name registered by the CMakeLists.txt files of this
repository (test-vulkan-canvas-engine) (build directories and third_party are skipped) and compares it with
the names the appendix lists. A name counts as listed when it starts a table row
of the catalogue as \\texttt{name} or \\cd{name}, with the underscores written
plain or as \\_ . The script fails (exit 1) when a registered test is missing
from the catalogue, or when the catalogue lists a test that is not registered.

Registrations understood (the forms this tree uses):
  add_test(NAME literal ...)
  vce_add_pure_test(name ...) and vce_add_ui_test(name ...)
  foreach(v a b ${LIST}) ... add_test(NAME prefix_${v} ...) ... endforeach()
    with the lists built by set(LIST ...) and list(APPEND LIST ...)

The font engine tests (vfe_*) are not registered here any more: they belong to the sibling
test-vulkan-font-engine (VFE_TEST_DIR, default ../test-vulkan-font-engine). When that checkout is present
its CMakeLists.txt is read and every vfe_* name the catalogue lists must be registered there (the
reverse is not required: that repository has its own catalogue); when it is absent the vfe_* names
of the catalogue are accepted without being checked, and the script says so.

Python 3 standard library only.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_CATALOGUE = os.path.join(os.path.dirname(ROOT), "doc-vulkan-canvas-engine", "manual", "chapters", "appendix-test-catalogue.tex")
SKIP_DIRS = {"third_party", ".git", ".cxx", "node_modules", "__pycache__"}


def skip_dir(name):
    return name in SKIP_DIRS or name == "build" or name.startswith("build-") \
        or name.startswith("build_") or name.startswith("cmake-build")


def cmake_files(root):
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if not skip_dir(d)]
        for f in filenames:
            if f == "CMakeLists.txt" or f.endswith(".cmake"):
                yield os.path.join(dirpath, f)


def strip_comments(text):
    return re.sub(r"#[^\n]*", "", text)


def split_args(s):
    return re.findall(r'"[^"]*"|[^\s()]+', s)


def tests_in(text):
    """Test names registered by one CMake file."""
    text = strip_comments(text)
    names = set()
    variables = {}

    def expand(items):
        out = []
        for it in items:
            m = re.fullmatch(r"\$\{(\w+)\}", it)
            if m:
                out.extend(variables.get(m.group(1), []))
            else:
                out.append(it.strip('"'))
        return [o for o in out if o]

    for m in re.finditer(r"\b(set|list)\(\s*(?:(APPEND)\s+)?(\w+)\s+([^)]*)\)", text, re.I):
        kind, append, var, rest = m.group(1).lower(), m.group(2), m.group(3), m.group(4)
        if kind == "list" and not append:
            continue
        items = expand(split_args(rest))
        if kind == "set":
            variables[var] = items
        else:
            variables.setdefault(var, []).extend(items)
    # list(APPEND VAR a b): the regex above reads "APPEND" as the optional group
    # only for the list form, so the variable name is group 3.

    for m in re.finditer(r"\badd_test\(\s*NAME\s+([^\s)]+)", text):
        if "${" not in m.group(1):
            names.add(m.group(1))
    for m in re.finditer(r"\bvce_add_(?:pure|ui)_test\(\s*([A-Za-z0-9_]+)", text):
        if m.group(1) != "name":
            names.add(m.group(1))
    for m in re.finditer(r"\bforeach\(\s*(\w+)\s+([^)]*)\)(.*?)\bendforeach\(", text, re.S):
        var, items, body = m.group(1), expand(split_args(m.group(2))), m.group(3)
        for t in re.finditer(r"\badd_test\(\s*NAME\s+([^\s)]+)", body):
            template = t.group(1)
            if "${" + var + "}" in template:
                for it in items:
                    names.add(template.replace("${" + var + "}", it))
    return names


def registered(root):
    names = set()
    for path in cmake_files(root):
        with open(path, encoding="utf-8", errors="replace") as f:
            names |= tests_in(f.read())
    return names


def font_engine_tests():
    engine = os.environ.get("VFE_TEST_DIR") or os.path.join(os.path.dirname(ROOT), "test-vulkan-font-engine")
    path = os.path.join(engine, "CMakeLists.txt")
    if not os.path.isfile(path):
        return None
    with open(path, encoding="utf-8", errors="replace") as f:
        return {n for n in tests_in(f.read()) if n.startswith("vfe_")}


def catalogued(path):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    names = set()
    for line in text.splitlines():
        m = re.match(r"\s*\\(?:texttt|cd)\{([A-Za-z0-9_\\]+)\}\s*&", line)
        if m:
            names.add(m.group(1).replace("\\_", "_"))
    return names


def main(argv):
    path = argv[1] if len(argv) > 1 else DEFAULT_CATALOGUE
    if not os.path.isfile(path):
        print("check_test_catalog: no catalogue at %s" % path)
        return 1
    reg = registered(ROOT)
    engine = font_engine_tests()
    note = ""
    listed = catalogued(path)
    if engine is None:
        note = "note: test-vulkan-font-engine checkout not found; vfe_* names are not verified"
        listed = {n for n in listed if not n.startswith("vfe_")}
        reg = {n for n in reg if not n.startswith("vfe_")}
    else:
        # vfe_* names are registered by test-vulkan-font-engine (all of its tests need not be listed here).
        reg |= {n for n in engine if n in listed}
    missing = sorted(reg - listed)
    extra = sorted(listed - reg)
    if missing or extra:
        for n in missing:
            print("missing from the catalogue: \\texttt{%s}" % n.replace("_", "\\_"))
        for n in extra:
            print("in the catalogue but not registered: \\texttt{%s}" % n.replace("_", "\\_"))
        if note:
            print(note)
        return 1
    print("test catalogue ok: %d tests" % len(reg))
    if note:
        print(note)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
