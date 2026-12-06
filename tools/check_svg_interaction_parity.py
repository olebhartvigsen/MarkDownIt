#!/usr/bin/env python3
"""Compare SVG interaction dumps from macOS and Windows."""

import argparse
import json
from pathlib import Path

FIXTURES = (
    "shapes.svg", "pointer-events.svg", "hidden.svg", "clip.svg", "links.svg",
    "fragments.svg", "focus.svg", "states.svg", "anim-basic.svg", "anim-timing.svg",
    "text.svg", "show-hide.svg", "filter.svg", "filter-self-hide.svg", "toggle.svg",
    "target-filter.svg", "filter-large.svg", "external-resources.svg", "script-inert.svg",
    "animated-architecture.svg",
)


def validate(data):
    if not isinstance(data, dict) or set(data) != {"schema", "reference", "cases"}:
        raise ValueError("invalid interaction dump fields")
    if data["schema"] != 1 or data["reference"] != "macOS":
        raise ValueError("invalid interaction dump schema")
    if not isinstance(data["cases"], list):
        raise ValueError("missing interaction cases")
    found = {}
    for case in data["cases"]:
        if set(case) != {"file", "ids", "hits", "hidden", "zooms", "focus", "restyle", "animation", "visible"}:
            raise ValueError("invalid interaction case")
        name = case["file"]
        if name in found:
            raise ValueError(f"duplicate fixture {name}")
        if not isinstance(case["ids"], list) or not all(isinstance(v, str) for v in case["ids"]):
            raise ValueError(f"invalid ids for {name}")
        if not isinstance(case["hits"], list) or not isinstance(case["hidden"], list):
            raise ValueError(f"invalid state for {name}")
        found[name] = case
    if set(found) != set(FIXTURES):
        raise ValueError("interaction fixture inventory mismatch")
    return found


def compare(macos, windows):
    left = validate(macos)
    right = validate(windows)
    for name in FIXTURES:
        if left[name] != right[name]:
            raise ValueError(f"interaction dump differs for {name}")
    return len(FIXTURES)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("macos")
    parser.add_argument("windows")
    args = parser.parse_args()
    macos = json.loads(Path(args.macos).read_text(encoding="utf-8"))
    windows = json.loads(Path(args.windows).read_text(encoding="utf-8"))
    print(f"SVG interaction parity: {compare(macos, windows)} fixtures")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
