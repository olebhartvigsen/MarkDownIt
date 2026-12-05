#!/usr/bin/env python3
"""Static policy check for SVG interaction shell boundaries."""

import argparse
import re
import sys
from pathlib import Path

SHELL_FILES = (
    "src/app.cpp", "src/macos/main_mac.mm", "src/macos/content_view_mac.mm",
)


def check(root):
    root = Path(root)
    errors = []
    for rel in SHELL_FILES:
        text = (root / rel).read_text(encoding="utf-8")
        lines = text.splitlines()
        for line_no, line in enumerate(lines, 1):
            if re.search(r"ShellExecute(?:Ex)?W?\s*\(", line):
                context = "\n".join(lines[max(0, line_no-80):line_no])
                if ("safeScheme" not in context and "IsOpenableUrl" not in context
                        and "ResolveLinkAction" not in context
                        and "https://" not in line and "http://" not in line):
                    errors.append(f"{rel}:{line_no}: shell open outside SvgLinkPolicy action path")
    shared = "\n".join((root / p).read_text(encoding="utf-8") for p in (
        "src/svgtree.cpp", "src/svginteraction.cpp", "src/svglink.cpp", "src/svgsmil.cpp") if (root / p).is_file())
    for rel in SHELL_FILES:
        text = (root / rel).read_text(encoding="utf-8")
        if "pointer-events" in text:
            errors.append(f"{rel}: pointer-events was interpreted outside shared SVG code")
    if not shared:
        errors.append("missing shared SVG policy sources")
    for rel in ("src/app.cpp", "src/macos/content_view_mac.mm"):
        text=(root/rel).read_text(encoding="utf-8")
        if "ResolveLinkAction" not in text:
            errors.append(f"{rel}: SVG shell link routing bypasses SvgLinkAction")
    return errors


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("root", nargs="?")
    args = parser.parse_args()
    errors = check(args.root or ".")
    if errors:
        print("\n".join(errors))
        return 1
    print("SVG interaction policy static check: green")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
