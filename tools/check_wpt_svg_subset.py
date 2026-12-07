#!/usr/bin/env python3
"""Validate the pinned WPT SVG subset vendored for MarkDownIt."""

import argparse
import hashlib
import json
import re
from pathlib import Path


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def validate_repository(root):
    root = Path(root).resolve()
    missing = []
    source = None
    manifest_path = root / "tools" / "wpt-svg-subset.json"
    if not manifest_path.is_file():
        return {"missing": ["tools/wpt-svg-subset.json"], "fixtures": 0, "source": source}

    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        source = manifest.get("source")
        commit = manifest.get("commit")
        cases = manifest.get("cases")
        if manifest.get("schema") != 1:
            missing.append("wpt SVG manifest schema")
        if source != "web-platform-tests/wpt":
            missing.append("wpt SVG source")
        if not re.fullmatch(r"[0-9a-f]{40}", commit or ""):
            missing.append("wpt SVG pinned commit")
        if not isinstance(cases, list) or len(cases) < 8:
            missing.append("wpt SVG subset has fewer than 8 cases")
            cases = cases if isinstance(cases, list) else []
    except (json.JSONDecodeError, OSError) as error:
        return {"missing": [f"invalid wpt SVG manifest: {error}"], "fixtures": 0, "source": source}

    fixture_dir = root / "tests" / "fixtures" / "wpt-svg"
    for case in cases:
        if not isinstance(case, dict):
            missing.append("malformed wpt SVG case")
            continue
        for role in ("test", "reference"):
            name = case.get(role)
            if not name:
                missing.append(f"missing wpt SVG {role} name")
                continue
            path = fixture_dir / name
            if not path.is_file():
                missing.append(f"tests/fixtures/wpt-svg/{name}")
                continue
            expected = case.get(f"{role}_sha256")
            if expected and sha256(path) != expected:
                missing.append(f"sha256 mismatch: tests/fixtures/wpt-svg/{name}")

    cmake_path = root / "CMakeLists.txt"
    if cmake_path.is_file():
        cmake = cmake_path.read_text(encoding="utf-8")
        if "tests/fixtures/wpt-svg" not in cmake:
            missing.append("CMakeLists.txt: wpt SVG fixture set is not registered")
    else:
        missing.append("CMakeLists.txt")

    workflow_path = root / ".github" / "workflows" / "build.yml"
    if workflow_path.is_file():
        workflow = workflow_path.read_text(encoding="utf-8")
        if "wpt-svg-subset.json" not in workflow:
            missing.append("build.yml: WPT SVG subset gate is not registered")
    else:
        missing.append("build.yml")

    parity_path = root / "tools" / "check_svg_parity.py"
    if parity_path.is_file():
        parity = parity_path.read_text(encoding="utf-8")
        if "wpt-svg" not in parity:
            missing.append("tools/check_svg_parity.py: WPT SVG inventory is not registered")
    else:
        missing.append("tools/check_svg_parity.py")

    return {"missing": missing, "fixtures": len(cases), "source": source}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", nargs="?", default=".")
    args = parser.parse_args()
    report = validate_repository(args.root)
    if report["missing"]:
        print("WPT SVG subset: incomplete")
        for item in report["missing"]:
            print(f"missing: {item}")
        return 1
    print(f"WPT SVG subset: complete ({report['fixtures']} pinned cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
