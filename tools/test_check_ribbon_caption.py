#!/usr/bin/env python3
"""Tests for check_ribbon_caption.py on synthetic captures."""

import contextlib
import io
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_ribbon_caption as cc  # noqa: E402

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    Image = None


def make_capture(path, strip, selected_ink, other_ink, card=None):
    """A capture shaped like the QA walk's: a File tab, then two captions."""
    assert Image is not None
    image = Image.new("RGB", (400, 120), (255, 255, 255))
    # The window's left border and the File tab, both the app's blue.
    for y in range(0, 120):
        for x in range(0, 12):
            image.putpixel((x, y), (0, 159, 243))
    for y in range(30, 52):
        for x in range(12, 68):
            image.putpixel((x, y), (25, 121, 202))
    # The tab strip.
    for y in range(30, 52):
        for x in range(68, 400):
            image.putpixel((x, y), strip)
    # The selected tab's card, when the capture has one.
    if card is not None:
        for y in range(30, 52):
            for x in range(68, 130):
                image.putpixel((x, y), card)
    # Two captions, drawn as solid glyph blocks.
    for y in range(34, 48):
        for x in range(82, 112):
            image.putpixel((x, y), selected_ink)
        for x in range(142, 177):
            image.putpixel((x, y), other_ink)
    image.save(path)


@unittest.skipIf(Image is None, "pillow is not installed")
class RibbonCaptionTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()

    def quiet_check(self, path, dark):
        with contextlib.redirect_stdout(io.StringIO()):
            return cc.check(path, dark)

    def capture(self, name, *args, **kwargs):
        path = os.path.join(self.dir, name)
        make_capture(path, *args, **kwargs)
        return path

    def test_dark_captions_at_the_same_ink_pass(self):
        path = self.capture("dark.png", (0, 0, 0), (255, 255, 255),
                            (239, 239, 239), card=(32, 32, 32))
        ok, strip_lum = self.quiet_check(path, True)
        self.assertTrue(ok)
        self.assertEqual(strip_lum, 0)

    def test_dark_selected_caption_in_the_disabled_ink_fails(self):
        # The reported bug: the selected tab drawn with the disabled ink.
        path = self.capture("dark.png", (0, 0, 0), (184, 184, 184),
                            (239, 239, 239), card=(32, 32, 32))
        ok, _ = self.quiet_check(path, True)
        self.assertFalse(ok)

    def test_light_captions_at_the_same_ink_pass(self):
        path = self.capture("dark.png", (255, 255, 255), (60, 60, 60),
                            (60, 60, 60), card=(255, 255, 255))
        ok, _ = self.quiet_check(path, False)
        self.assertTrue(ok)

    def test_light_selected_caption_too_pale_fails(self):
        path = self.capture("dark.png", (255, 255, 255), (150, 150, 150),
                            (60, 60, 60), card=(255, 255, 255))
        ok, _ = self.quiet_check(path, False)
        self.assertFalse(ok)

    def test_missing_captions_are_an_error(self):
        path = os.path.join(self.dir, "blank.png")
        assert Image is not None
        Image.new("RGB", (400, 120), (0, 0, 0)).save(path)
        with self.assertRaises(SystemExit):
            cc.measure(path, True)

    def test_main_needs_a_directory_argument(self):
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(cc.main(["check_ribbon_caption.py"]), 2)


if __name__ == "__main__":
    unittest.main()
