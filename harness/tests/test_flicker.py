import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

try:
    from PIL import Image
    HAVE_PIL = True
except ImportError:
    HAVE_PIL = False

try:
    import numpy  # noqa: F401
    HAVE_NUMPY = True
except ImportError:
    HAVE_NUMPY = False

from vhlib import flicker  # noqa: E402


def make(tmp, specs, size=(64, 48)):
    """specs: list of (va, callable(x, y) -> gray) -> BMP files named like the exe's dump."""
    for i, (va, fn, sz) in enumerate(specs):
        w, h = sz or size
        im = Image.new("RGB", (w, h))
        im.putdata([(fn(x, y),) * 3 for y in range(h) for x in range(w)])
        im.save(Path(tmp) / f"dump_{i:05d}_{va}.bmp")
    return str(Path(tmp) / "dump")


@unittest.skipUnless(HAVE_PIL and HAVE_NUMPY, "needs Pillow and numpy")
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

    def test_numbering_gap_does_not_form_a_blink_triple(self):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y, v=v: v, None)
                              for v in (100, 20, 100, 100)])
            files = flicker.frames(prefix)
            r = flicker.analyze([files[0], files[1], files[3]])
        self.assertIsNone(r["blink_pct_max"])
        self.assertIsNone(r["block_blink_per_frame_max"])

    def test_wrong_size_frame_breaks_blink_triple(self):
        r = self.run_specs([("00A00000", lambda x, y: 100, None),
                            ("00A00000", lambda x, y: 20, None),
                            ("00B00000", lambda x, y: 20, (16, 16)),
                            ("00A00000", lambda x, y: 100, None)])
        self.assertIsNone(r["blink_pct_max"])
        self.assertIsNone(r["block_blink_per_frame_max"])

    def test_duplicate_or_reversed_numbers_are_not_consecutive(self):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y, v=v: v, None)
                              for v in (100, 20, 100)])
            files = flicker.frames(prefix)
            for selected in ([files[0], files[1], files[1]],
                             [files[2], files[1], files[0]]):
                self.assertIsNone(flicker.analyze(selected)["blink_pct_max"])

    def test_reports_actual_center_frame_after_wrong_size_frame(self):
        with tempfile.TemporaryDirectory() as d:
            values = [(100, None), (100, None), (100, (16, 16)),
                      (100, None), (20, None), (100, None)]
            prefix = make(d, [("00A00000", lambda x, y, v=v: v, size)
                              for v, size in values])
            files = flicker.frames(prefix)
            for i, f in enumerate(files):
                f.rename(f.with_name(f"dump_{i + 7:05d}_00A00000.bmp"))
            r = flicker.analyze(flicker.frames(prefix))
        self.assertEqual(r["worst_frames"], [3])  # input index of triple start
        self.assertEqual(r["worst_center_frame_numbers"], [11])
        self.assertIn("center frame numbers [11]", flicker.render(r))

    def test_pacing_does_not_divide_by_zero_for_repeated_files(self):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y: 100, None)] * 3)
            f = flicker.frames(prefix)[0]
            self.assertEqual(flicker.analyze([f] * 5)["pacing"], {})

    def test_pacing_rejects_partially_repeated_files(self):
        import os
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y: 100, None)] * 2)
            f, g = flicker.frames(prefix)
            os.utime(f, ns=(1_000_000_000, 1_000_000_000))
            os.utime(g, ns=(1_016_000_000, 1_016_000_000))
            self.assertEqual(flicker.pacing([f, f, f, f, g]), {})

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


@unittest.skipUnless(HAVE_PIL, "needs Pillow")
class RoiContrast(unittest.TestCase):
    def test_ground_roi_finds_a_subthreshold_shadow_that_disappears_and_returns(self):
        with tempfile.TemporaryDirectory() as d:
            scene = lambda shade: lambda x, y: shade if x < 20 else 100
            prefix = make(d, [("00A00000", scene(v), None) for v in (85, 100, 100, 85)])
            r = flicker.roi_contrast(flicker.frames(prefix), (0, 20, 20, 40), (25, 20, 45, 40))
            self.assertEqual([x["contrast"] for x in r["frames"]], [-15, 0, 0, -15])
            self.assertEqual([x["frame"] for x in r["events"]], [1, 3])

    def test_ground_roi_ignores_common_brightness_changes(self):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y, n=n: n, None) for n in (90, 120, 90)])
            r = flicker.roi_contrast(flicker.frames(prefix), (0, 20, 20, 40), (25, 20, 45, 40))
            self.assertEqual(r["events"], [])

    def test_ground_roi_does_not_compare_frames_across_a_numbering_gap(self):
        with tempfile.TemporaryDirectory() as d:
            scene = lambda shade: lambda x, y: shade if x < 20 else 100
            prefix = make(d, [("00A00000", scene(v), None) for v in (85, 100, 100, 100)])
            files = flicker.frames(prefix)
            r = flicker.roi_contrast([files[0], *files[2:]], (0, 20, 20, 40), (25, 20, 45, 40))
            self.assertEqual(r["pairs"], 1)
            self.assertEqual(r["events"], [])

    def test_ground_roi_rejects_overlapping_or_out_of_frame_boxes(self):
        with tempfile.TemporaryDirectory() as d:
            prefix = make(d, [("00A00000", lambda x, y: 100, None)] * 3)
            files = flicker.frames(prefix)
            for control in ((10, 20, 30, 40), (50, 20, 65, 40)):
                with self.assertRaises(ValueError):
                    flicker.roi_contrast(files, (0, 20, 20, 40), control)

    def test_wrong_size_frames_are_reported_without_losing_valid_pairs(self):
        with tempfile.TemporaryDirectory() as d:
            scene = lambda shade: lambda x, y: shade if x < 20 else 100
            specs = [("00A00000", scene(v), size) for v, size in
                     ((85, (16, 16)), (85, None), (100, None), (85, (16, 16)), (85, None), (100, None))]
            prefix = make(d, specs)
            r = flicker.roi_contrast(flicker.frames(prefix), (0, 20, 20, 40), (25, 20, 45, 40))
            self.assertEqual(r["frame_size"], [64, 48])
            self.assertEqual(r["skipped"], [{"frame": 0, "size": [16, 16]}, {"frame": 3, "size": [16, 16]}])
            self.assertEqual(r["pairs"], 2)
            self.assertEqual([x["frame"] for x in r["events"]], [2, 5])


if __name__ == "__main__":
    unittest.main()
