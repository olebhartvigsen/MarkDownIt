#!/usr/bin/env python3
"""Tests for check_duplicate_impls.py, each with a deliberately bad tree."""

import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_duplicate_impls as dup  # noqa: E402


GOOD = """\
#import "app_mac.h"

@implementation MdAppDelegate
- (void)one {}
@end

@implementation MdWindow
- (void)two {}
@end
"""

TWICE = """\
#import "app_mac.h"

@implementation MdAppDelegate
- (void)one {}
@end

// A comment that mentions @implementation MdAppDelegate is not one.
@implementation MdAppDelegate
- (void)one {}
@end
"""


class DuplicateImplementations(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        os.makedirs(os.path.join(self.root, "src", "macos"))

    def tearDown(self):
        shutil.rmtree(self.root)

    def write(self, name, text):
        path = os.path.join(self.root, "src", "macos", name)
        with open(path, "w", encoding="utf-8") as handle:
            handle.write(text)

    def errors(self):
        return dup.run(self.root)[0]

    def test_one_implementation_per_class_passes(self):
        self.write("good.mm", GOOD)
        self.assertEqual(self.errors(), [])

    def test_a_repeated_implementation_fails(self):
        self.write("bad.mm", TWICE)
        errors = self.errors()
        self.assertEqual(len(errors), 1, errors)
        self.assertIn("@implementation MdAppDelegate appears 2 times",
                      errors[0])
        self.assertIn("bad.mm", errors[0])

    def test_the_same_class_in_two_files_passes(self):
        # A category in another file is a different thing and stays
        # allowed; the check is per file.
        self.write("one.mm", GOOD)
        self.write("two.mm", GOOD)
        self.assertEqual(self.errors(), [])

    def test_a_plain_c_source_is_not_scanned(self):
        self.write("plain.cpp", TWICE)
        self.assertEqual(self.errors(), [])


if __name__ == "__main__":
    unittest.main()
