#!/usr/bin/env python3
import copy
import unittest

from check_svg_interaction_parity import FIXTURES, compare


def trace():
    return {"schema": 1, "reference": "macOS", "cases": [
        {"file": name, "ids": ["one"], "hits": [{"u": 20.0, "v": 20.0, "id": "one"}], "hidden": [], "zooms": [0.4, 1.0, 2.0], "focus": ["one"], "restyle": [], "animation": [], "visible": ["one"]}
        for name in FIXTURES
    ]}


class InteractionParityTests(unittest.TestCase):
    def test_equal(self):
        self.assertEqual(compare(trace(), trace()), len(FIXTURES))

    def test_changed_hit_must_fail(self):
        actual = copy.deepcopy(trace())
        actual["cases"][0]["hits"][0]["id"] = "moved"
        with self.assertRaises(ValueError):
            compare(trace(), actual)

    def test_missing_fixture_must_fail(self):
        actual = copy.deepcopy(trace())
        actual["cases"].pop()
        with self.assertRaises(ValueError):
            compare(trace(), actual)


if __name__ == "__main__":
    unittest.main()
