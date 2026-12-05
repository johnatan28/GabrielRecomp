import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

try:
    import numpy  # noqa: F401
    from PIL import Image
    HAVE = True
except ImportError:
    HAVE = False

from vhlib import flicker  # noqa: E402


def make(tmp, specs, size=(64, 48)):
    """specs: list of (va, callable(x, y) -> gray) -> BMP files named like the exe's dump."""
    for i, (va, fn, sz) in enumerate(specs):
        w, h = sz or size
        im = Image.new("RGB", (w, h))
        im.putdata([(fn(x, y),) * 3 for y in range(h) for x in range(w)])
        im.save(Path(tmp) / f"dump_{i:05d}_{va}.bmp")
    return str(Path(tmp) / "dump")


@unittest.skipUnless(HAVE, "needs Pillow and numpy")
class Flicker(unittest.TestCase):
    def run_specs(self, specs):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, specs)
            return flicker.analyze(flicker.frames(prefix))

    def test_static_scene_has_no_blink(self):
        r = self.run_specs([("00A00000", lambda x, y: 90, None)] * 8)
        self.assertEqual(r["blink_pct_max"], 0.0)
        self.assertEqual(r["odd_size_frames"], 0)

    def test_smooth_camera_motion_is_not_blink(self):
        specs = [("00A00000", (lambda s: lambda x, y: (x * 4 + s * 30) % 250)(s), None) for s in range(8)]
        r = self.run_specs(specs)
        self.assertLess(r["blink_pct_max"], 1.0)
        self.assertGreater(r["motion_pct_median"], 10.0)        # it did move

    def test_a_shadow_that_pops_out_for_one_frame_is_blink(self):
        base = lambda x, y: 120                                  # noqa: E731
        shadow = lambda x, y: 10 if (y > 24 and x < 40) else 120  # noqa: E731
        r = self.run_specs([("00A00000", base, None)] * 3 + [("00A00000", shadow, None)] + [("00A00000", base, None)] * 3)
        self.assertGreater(r["blink_pct_max"], 20.0)
        self.assertIn(2, r["worst_frames"])                      # the triple centred on the odd frame
        self.assertGreaterEqual(r["block_blink_per_frame_max"], 2)   # whole blocks (the test image only has 3x2 of them)

    def test_fine_texture_noise_does_not_trip_the_block_measure(self):
        # every other frame the 1-px stripes shift by one pixel: lots of pixel blinks, block means unchanged
        specs = [("00A00000", (lambda s: lambda x, y: 200 if (x + s) % 2 else 20)(s % 2), None) for s in range(8)]
        r = self.run_specs(specs)
        self.assertGreater(r["blink_pct_max"], 50.0)
        self.assertEqual(r["block_blink_per_frame_max"], 0)

    def test_pacing_finds_a_hitch_and_a_steady_60(self):
        import os
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y: 90, None)] * 12)
            files = flicker.frames(prefix)
            t = 1_000_000_000
            for i, f in enumerate(files):
                t += 16_700_000 if i != 6 else 90_000_000          # one 90 ms hitch in a steady 60 fps
                os.utime(f, ns=(t, t))
            q = flicker.pacing(files)
        self.assertEqual(q["hitches_over_2x_median"], 1)
        self.assertEqual(q["gap_ms_max"], 90.0)
        self.assertAlmostEqual(q["gap_ms_median"], 16.7, delta=0.2)

    def test_wrong_target_presented_shows_as_odd_size(self):
        ok = ("00A00000", lambda x, y: 100, None)
        r = self.run_specs([ok, ok, ("00B00000", lambda x, y: 100, (16, 16)), ok, ok])
        self.assertEqual(r["odd_size_frames"], 1)
        self.assertEqual(r["va_counts"]["00B00000"], 1)
        self.assertIn("different size", flicker.render(r))


if __name__ == "__main__":
    unittest.main()
