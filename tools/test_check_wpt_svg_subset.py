#!/usr/bin/env python3
"""Unit tests for the pinned WPT SVG subset gate."""

import json
import tempfile
import unittest
from pathlib import Path

from check_wpt_svg_subset import validate_repository


class WptSvgSubsetTest(unittest.TestCase):
    def test_repository_subset_is_complete_and_pinned(self):
        root = Path(__file__).resolve().parents[1]
        report = validate_repository(root)
        self.assertEqual(report["missing"], [])
        self.assertGreaterEqual(report["fixtures"], 8)
        self.assertEqual(report["source"], "web-platform-tests/wpt")

    def test_missing_fixture_is_reported(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "tools").mkdir()
            (root / "tests" / "fixtures" / "wpt-svg").mkdir(parents=True)
            (root / "tools" / "wpt-svg-subset.json").write_text(json.dumps({
                "source": "web-platform-tests/wpt",
                "commit": "0123456789",
                "cases": [{"test": "missing.svg", "reference": "missing-ref.svg"}],
            }), encoding="utf-8")
            report = validate_repository(root)
            self.assertTrue(any("missing.svg" in item for item in report["missing"]))


if __name__ == "__main__":
    unittest.main()
