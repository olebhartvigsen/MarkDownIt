#!/usr/bin/env python3
"""Check that a mac source defines one @implementation per class.

A file with two `@implementation MdAppDelegate` blocks compiles and the
second block wins at run time, so a fix applied to the first one looks
dead and a stale method silently shadows the real one. That happened in
main_mac.mm, where the first block looked live for a whole review pass
(menu review, the duplicate hazard the owner answered).

The gate fails when the same @implementation name appears twice in one
file. A class split across two files is fine and stays fine: the check
is per file, because Objective-C only merges categories, not two
implementations.

Usage: python3 tools/check_duplicate_impls.py [repo-root]
"""

import os
import re
import sys

SCAN_DIR = os.path.join("src", "macos")
SCAN_EXT = (".mm", ".m")

IMPLEMENTATION = re.compile(r"^\s*@implementation\s+([A-Za-z_]\w*)")


def run(root):
    """Return (errors, files_checked) for the mac sources under root."""
    errors = []
    checked = 0
    base = os.path.join(root, SCAN_DIR)
    if not os.path.isdir(base):
        return (["missing directory: " + SCAN_DIR], 0)
    for name in sorted(os.listdir(base)):
        if not name.endswith(SCAN_EXT):
            continue
        path = os.path.join(base, name)
        if not os.path.isfile(path):
            continue
        checked += 1
        with open(path, encoding="utf-8", errors="replace") as handle:
            text = handle.read()
        seen = {}
        for number, line in enumerate(text.split("\n"), 1):
            # A comment that names an @implementation is not a definition.
            stripped = line.lstrip()
            if stripped.startswith("//") or stripped.startswith("*"):
                continue
            match = IMPLEMENTATION.match(line)
            if not match:
                continue
            seen.setdefault(match.group(1), []).append(number)
        rel = os.path.join(SCAN_DIR, name).replace(os.sep, "/")
        for impl, lines in sorted(seen.items()):
            if len(lines) > 1:
                where = ", ".join(str(line) for line in lines)
                errors.append(
                    "%s: @implementation %s appears %d times (lines %s)"
                    % (rel, impl, len(lines), where))
    return (errors, checked)


def main() -> int:
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(
        os.path.dirname(os.path.abspath(__file__)))
    errors, checked = run(root)
    if errors:
        for error in errors:
            print("FAIL: " + error)
        return 1
    print("duplicate implementations: none in %d mac source files" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
