#!/usr/bin/env python3
"""Compare text-free SVG capture probe points across platforms."""

import argparse
import json
from pathlib import Path

STATES = (
    "svg-base", "svg-hover", "svg-active", "svg-focus", "svg-link-fragment",
    "svg-anim-0", "svg-anim-mid", "svg-anim-end", "svg-filter-a",
    "svg-filter-all", "svg-target-b", "svg-toggle-on", "svg-toggle-off",
    "svg-edit-mode-base", "svg-hover-routed", "svg-focus-routed",
    "svg-filter-a-routed", "svg-print",
)


def validate(data):
    if not isinstance(data, dict) or set(data) != {"schema", "states"}:
        raise ValueError("invalid capture probe fields")
    if data["schema"] != 1:
        raise ValueError("invalid capture probe schema")
    found = {}
    for state in data["states"]:
        if set(state) != {"name", "rgb"}:
            raise ValueError("invalid capture state")
        rgb = state["rgb"]
        if not isinstance(rgb, list) or len(rgb) != 3:
            raise ValueError("invalid capture probe rgb")
        found[state["name"]] = rgb
    if set(found) != set(STATES):
        raise ValueError("capture state inventory mismatch")
    return found


def compare(macos, windows, tolerance=8):
    left = validate(macos)
    right = validate(windows)
    for state in STATES:
        for channel, (a, b) in enumerate(zip(left[state], right[state])):
            if abs(a-b) > tolerance:
                raise ValueError(f"{state}: channel {channel} differs: {a} != {b}")
    return len(STATES)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("macos")
    parser.add_argument("windows")
    args = parser.parse_args()
    macos = json.loads(Path(args.macos).read_text(encoding="utf-8"))
    windows = json.loads(Path(args.windows).read_text(encoding="utf-8"))
    print(f"SVG capture probes: {compare(macos, windows)} states")


if __name__ == "__main__":
    raise SystemExit(main())
