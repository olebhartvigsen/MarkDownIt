#!/usr/bin/env python3
import copy
import unittest

from check_svg_capture_probes import STATES, compare


def trace():
    return {"schema": 1, "states": [{"name": name, "rgb": [128, 64, 32]} for name in STATES]}


class CaptureProbeTests(unittest.TestCase):
    def test_equal(self):
        self.assertEqual(compare(trace(), trace()), len(STATES))

    def test_channel_drift_must_fail(self):
        actual = copy.deepcopy(trace())
        actual["states"][0]["rgb"][0] += 9
        with self.assertRaises(ValueError):
            compare(trace(), actual)


if __name__ == "__main__":
    unittest.main()
