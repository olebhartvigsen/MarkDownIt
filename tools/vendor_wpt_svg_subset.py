#!/usr/bin/env python3
"""Re-vendor the pinned WPT SVG subset. Run only for an intentional pin update."""

import argparse
import hashlib
import json
import urllib.request
from pathlib import Path


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path("."))
    args = parser.parse_args()
    root = args.root.resolve()
    manifest_path = root / "tools" / "wpt-svg-subset.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    commit = manifest["commit"]
    fixture_dir = root / "tests" / "fixtures" / "wpt-svg"
    fixture_dir.mkdir(parents=True, exist_ok=True)

    for case in manifest["cases"]:
        for role in ("test", "reference"):
            upstream = case[f"upstream_{role}"]
            name = case[role]
            url = f"https://raw.githubusercontent.com/web-platform-tests/wpt/{commit}/{upstream}"
            with urllib.request.urlopen(url, timeout=30) as response:
                data = response.read()
            actual = sha256(data)
            expected = case[f"{role}_sha256"]
            if actual != expected:
                raise SystemExit(f"Upstream changed at pinned commit for {name}: {actual} != {expected}")
            (fixture_dir / name).write_bytes(data)

    print(f"WPT SVG subset refreshed unchanged at {commit}: {len(manifest['cases'])} cases")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
