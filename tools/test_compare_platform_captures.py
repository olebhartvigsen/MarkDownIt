#!/usr/bin/env python3
import contextlib
import io
import os
import tempfile
import unittest

from PIL import Image, ImageDraw

from compare_platform_captures import (TRIM_RIGHT, compare_settings_state,
                                       load_state_pane)


def settings_frame(blank_sidebar=False):
    image = Image.new("L", (400, 200), 255)
    draw = ImageDraw.Draw(image)
    if not blank_sidebar:
        for y in (30, 65, 100, 135, 170):
            draw.rectangle((15, y, 75, y + 5), fill=0)
    for y in (40, 90, 140):
        draw.rectangle((145, y, 300, y + 5), fill=0)
    return image


class CompareSettingsCaptures(unittest.TestCase):
    def test_populated_sidebar_and_content_pass(self):
        frame = settings_frame()
        with contextlib.redirect_stdout(io.StringIO()):
            fails, warns = compare_settings_state(frame, frame,
                                                    "settings-general")
        self.assertEqual(fails, [])
        self.assertEqual(warns, [])

    def test_settings_crop_keeps_full_client_boundary(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "settings.png")
            settings_frame().save(path)
            settings = load_state_pane(
                path, (0, 0, 400, 200), "settings-general")
            document = load_state_pane(path, (0, 0, 400, 200), "doc")
        self.assertEqual(settings.size, (400, 200))
        self.assertEqual(document.size, (400 - TRIM_RIGHT, 200))

    def test_blank_sidebar_fails(self):
        with contextlib.redirect_stdout(io.StringIO()):
            fails, _ = compare_settings_state(
                settings_frame(blank_sidebar=True), settings_frame(),
                "settings-general")
        self.assertTrue(any("mac sidebar is blank" in fail for fail in fails))


if __name__ == "__main__":
    unittest.main()
