#!/usr/bin/env python3
import tempfile
import unittest
from pathlib import Path

from check_svg_interaction_policy import check


class PolicyTests(unittest.TestCase):
    def test_clean_repository(self):
        self.assertEqual(check("."), [])

    def test_shell_open_must_be_action_guarded(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            (root / "src").mkdir()
            (root / "src/app.cpp").write_text("ShellExecuteW(hwnd, nullptr, url, nullptr, nullptr, SW_SHOWNORMAL);\n", encoding="utf-8")
            (root / "src/macos").mkdir()
            (root / "src/macos/main_mac.mm").write_text("// clean\n", encoding="utf-8")
            (root / "src/macos/content_view_mac.mm").write_text("// clean\n", encoding="utf-8")
            errors = check(root)
            self.assertTrue(any("shell open" in e for e in errors))


if __name__ == "__main__":
    unittest.main()
