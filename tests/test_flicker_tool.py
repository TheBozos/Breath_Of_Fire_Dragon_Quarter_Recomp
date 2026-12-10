"""tools/bofdq_flicker.py: the A-B-A measure, the stops' timing, the report's regressions."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import bofdq_flicker

try:
    import numpy as np
except ImportError:  # the measure needs numpy; the rest does not
    np = None


@unittest.skipIf(np is None, 'numpy is not installed')
class FlickerMeasureTest(unittest.TestCase):
    def frames(self, n=6, value=60):
        return [np.full((4, 4, 3), value, dtype=np.int32) for _ in range(n)]

    def test_a_pixel_that_comes_back_flickers(self):
        f = self.frames()
        f[2][1, 1] = (0, 0, 0)  # dark, back, dark, back: three A-B-A triples (2, 3 between them, 4)
        f[4][1, 1] = (0, 0, 0)
        count, lit = bofdq_flicker.flicker_mask(f)
        self.assertEqual(count[1, 1], 3)
        self.assertEqual(int((count > 0).sum()), 1)
        self.assertFalse(lit.any())

    def test_a_change_that_stays_is_movement_not_flicker(self):
        f = self.frames()
        for later in f[3:]:
            later[2, 2] = (200, 0, 0)
        count, _ = bofdq_flicker.flicker_mask(f)
        self.assertEqual(int(count.sum()), 0)

    def test_small_changes_are_not_counted(self):
        f = self.frames()
        f[2][0, 0] = (80, 60, 60)  # 20 off: shading, not a flicker
        count, _ = bofdq_flicker.flicker_mask(f)
        self.assertEqual(int(count.sum()), 0)

    def test_lamps_are_told_apart(self):
        f = self.frames()
        f[2][3, 3] = (255, 230, 180)
        count, lit = bofdq_flicker.flicker_mask(f)
        self.assertEqual(count[3, 3], 1)
        self.assertTrue(lit[3, 3])

    def test_a_line_crossing_a_wall_in_a_pan_is_not_flicker(self):
        # A smooth wall with a texture, a dark line on it, the camera moving 4 pixels a frame.
        rng = np.random.default_rng(1)
        wall = rng.integers(40, 120, size=(64, 160, 1)).repeat(3, axis=2).astype(np.int32)
        wall[:, 70:72] = 0
        f = [np.roll(wall, -4 * k, axis=1)[:, :120] for k in range(6)]
        raw, _ = bofdq_flicker.flicker_mask(f)
        moved, valid, (x, y) = bofdq_flicker.aligned(f)
        count, _ = bofdq_flicker.flicker_mask(moved)
        self.assertEqual((x, y), (-20, 0))  # the picture moving left: b[p + d] matches a[p]
        self.assertEqual(int(((count > 0) & valid).sum()), 0)

    def test_a_flicker_survives_the_alignment(self):
        f = self.frames(6)
        f = [x + np.arange(4).reshape(1, 4, 1) * 0 for x in f]
        f[2][1, 1] = (0, 0, 0)
        moved, valid, d = bofdq_flicker.aligned(f)
        count, _ = bofdq_flicker.flicker_mask(moved)
        self.assertEqual(d, (0, 0))
        self.assertEqual(count[1, 1], 1)

    def test_a_black_picture_is_a_loading_screen(self):
        black = np.zeros((10, 10, 3), dtype=np.int32)
        black[4:6, 2:8] = 200  # the area's name
        self.assertTrue(bofdq_flicker.dark(black))
        self.assertFalse(bofdq_flicker.dark(self.frames(1)[0]))


class FlickerScheduleTest(unittest.TestCase):
    def test_stops_follow_the_bots_timing(self):
        # Measured on talk_route/s1_t008 (saved at 9587), with 25-frame nudges: the stops began at 9588, 9741, 9894.
        saved = bofdq_flicker.STICK
        try:
            bofdq_flicker.STICK = 25
            starts, end = bofdq_flicker.schedule(9587)
        finally:
            bofdq_flicker.STICK = saved
        self.assertEqual(starts[:3], [9588, 9741, 9894])
        self.assertGreater(end, starts[-1] + bofdq_flicker.CAPTURE_AT + bofdq_flicker.CAPTURED)

    def test_the_script_stops_once_per_direction(self):
        script = bofdq_flicker.bot_script()
        self.assertEqual(script.count('wait %d' % bofdq_flicker.WAIT), len(bofdq_flicker.STOPS))
        self.assertTrue(script.startswith('cheat noise on\n'))

    def test_a_stop_that_rose_is_a_regression(self):
        old = [{'state': 's', 'stops': [{'stop': 'up', 'pixels': 3}, {'stop': 'left', 'pixels': 5}]}]
        new = [{'state': 's', 'stops': [{'stop': 'up', 'pixels': 190}, {'stop': 'left', 'pixels': 9}]}]
        self.assertEqual(bofdq_flicker.regressions(new, old, 20), ['s, up: 3 -> 190 pixels'])

    def test_a_stop_that_fell_is_listed_apart(self):
        old = [{'state': 's', 'stops': [{'stop': 'up', 'pixels': 188}, {'stop': 'left', 'skipped': 'a loading screen'}]}]
        new = [{'state': 's', 'stops': [{'stop': 'up', 'pixels': 3}, {'stop': 'left', 'pixels': 40}]}]
        self.assertEqual(bofdq_flicker.changes(new, old, 20), ([], ['s, up: 188 -> 3 pixels']))


if __name__ == '__main__':
    unittest.main()
