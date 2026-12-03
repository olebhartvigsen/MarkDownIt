#!/usr/bin/env python3
"""Tests for the SVG interaction test-plan inventory and CI wiring."""

import io
import unittest
from contextlib import redirect_stdout
from unittest.mock import patch

from check_svg_interaction_testplan import validate_repository


class SvgInteractionTestPlanTests(unittest.TestCase):
    def test_repository_has_all_ten_layers(self):
        report = validate_repository(".")
        self.assertEqual(report["missing"], [])

    def test_main_prints_complete_report(self):
        with patch("sys.argv", ["tools/check_svg_interaction_testplan.py", "."]):
            from check_svg_interaction_testplan import main
            with redirect_stdout(io.StringIO()) as output:
                self.assertEqual(main(), 0)
                self.assertIn("SVG interaction test plan: complete", output.getvalue())


if __name__ == "__main__":
    unittest.main()
