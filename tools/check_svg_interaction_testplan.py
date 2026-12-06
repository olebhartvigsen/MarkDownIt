#!/usr/bin/env python3
"""Verify that all ten SVG interaction test-plan layers have durable artefacts."""

import argparse
import sys
from pathlib import Path

FIXTURES = (
    "shapes.svg", "pointer-events.svg", "hidden.svg", "clip.svg",
    "links.svg", "fragments.svg", "focus.svg", "states.svg",
    "anim-basic.svg", "anim-timing.svg", "text.svg", "show-hide.svg",
    "filter.svg", "filter-self-hide.svg", "toggle.svg",
    "target-filter.svg", "filter-large.svg", "external-resources.svg",
    "script-inert.svg", "animated-architecture.svg",
)


def has_text(root, path, needles):
    text = (root / path).read_text(encoding="utf-8")
    return all(needle in text for needle in needles)


def validate_repository(root_arg):
    root = Path(root_arg).resolve()
    missing = []

    fixture_dir = root / "tests/fixtures/svg-interaction"
    for name in FIXTURES:
        if not (fixture_dir / name).is_file():
            missing.append(str(fixture_dir.relative_to(root) / name))

    checks = (
        ("tools/check_svg_interaction_parity.py", (), "dump checker"),
        ("tools/test_check_svg_interaction_parity.py", (), "dump checker test"),
        ("tools/svg-interaction-oracle/oracle.mjs", (), "browser oracle"),
        ("tests/golden/svg-interaction-oracle.json", (), "browser oracle golden"),
        ("tests/svg_interaction_native_fixture.h", (), "native pixel fixture"),
        ("tools/check_svg_capture_probes.py", (), "capture probe checker"),
        ("tools/test_check_svg_capture_probes.py", (), "capture probe checker test"),
        ("tools/check_svg_interaction_policy.py", (), "security policy checker"),
        ("tools/test_check_svg_interaction_policy.py", (), "security policy checker test"),
        ("tests/transcripts/svg_interaction/hover-then-click-link.json", (), "interaction transcript"),
        ("tests/svg_interaction_mac_test.mm", (), "macOS native adapter suite"),
        ("tests/svg_interaction_win_test.cpp", (), "Windows native adapter suite"),
        ("references/svg-interaction-robustness.md", (), "robustness and performance record"),
        ("references/windows-qa-svg-interaction.md", (), "Windows manual QA record"),
        ("references/macos-qa.md", (), "macOS manual QA record"),
    )
    for path, _needles, label in checks:
        if not (root / path).is_file():
            missing.append(f"{path} ({label})")

    cmake = root / "CMakeLists.txt"
    cmake_text = cmake.read_text(encoding="utf-8")
    if "MarkDownIt.svg-interaction-dump" not in cmake_text:
        missing.append("CMakeLists.txt: MarkDownIt.svg-interaction-dump")

    workflow = (root / ".github/workflows/build.yml").read_text(encoding="utf-8")
    required_workflow = (
        "svg-interaction-dump", "svg-interaction-native", "oracle:",
        "svg-shared-sanitize", "check_svg_interaction_policy.py",
    )
    for needle in required_workflow:
        if needle not in workflow:
            missing.append(f"build.yml: {needle}")

    return {"missing": missing, "fixtures": len(FIXTURES)}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("root", nargs="?", default=".")
    args = parser.parse_args()
    root = args.root
    report = validate_repository(root)
    if report["missing"]:
        print("SVG interaction test plan: incomplete")
        for item in report["missing"]:
            print(f"missing: {item}")
        return 1
    print(f"SVG interaction test plan: complete ({report['fixtures']} fixtures)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
