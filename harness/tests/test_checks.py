import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import samples as S  # noqa: E402
from vhlib import checks, logparse  # noqa: E402


def run(lines, specs, ctx=None, ms=None):
    f = logparse.parse_text(iter(lines), ms)
    res = checks.evaluate(f, specs, ctx or checks.Ctx())
    return {r["id"]: r for r in res}, checks.verdict(res)


def state(lines, spec, ctx=None, ms=None):
    res, _ = run(lines, [spec], ctx, ms)
    return next(iter(res.values()))["state"]


class Positive(unittest.TestCase):
    def test_universal_on_healthy_log_completes(self):
        _, v = run(S.healthy(), checks.UNIVERSAL)
        self.assertEqual(v, "COMPLETED")

    def test_survives_duration_pass(self):
        ctx = checks.Ctx(ended_by="duration", planned_s=60)
        self.assertEqual(state(S.healthy(), {"id": "survives_duration"}, ctx), "PASS")

    def test_fps_checks_pass(self):
        self.assertEqual(state(S.healthy(fps=60), {"id": "fps_median_min", "value": 30}), "PASS")
        self.assertEqual(state(S.healthy(fps=60), {"id": "fps_p10_min", "value": 30}), "PASS")
        self.assertEqual(state(S.healthy(), {"id": "fps_no_stall", "below": 20, "min_seconds": 20}), "PASS")

    def test_allowed_bugcheck_code(self):
        self.assertEqual(state(S.BUGCHECK, {"id": "no_bugcheck", "allow": ["0x0A"]}), "PASS")


class Negative(unittest.TestCase):
    """Every gate must catch the failure it exists for."""

    def test_crash_fails(self):
        self.assertEqual(state(S.healthy() + S.CRASH, {"id": "no_crash"}), "FAIL")
        self.assertEqual(state(S.STACK_OVERFLOW, {"id": "no_crash"}), "FAIL")

    def test_bugcheck_fails(self):
        self.assertEqual(state(S.healthy() + S.BUGCHECK, {"id": "no_bugcheck"}), "FAIL")
        self.assertEqual(state(S.healthy() + S.BUGCHECK_EX, {"id": "no_bugcheck"}), "FAIL")

    def test_wild_icall_fails(self):
        self.assertEqual(state(S.healthy() + S.ICALL, {"id": "no_wild_icall"}), "FAIL")

    def test_watchdog_and_stall_fail(self):
        self.assertEqual(state(S.healthy() + S.WATCHDOG, {"id": "no_hang"}), "FAIL")
        self.assertEqual(state(S.healthy(), {"id": "no_hang"}, checks.Ctx(ended_by="stalled")), "FAIL")
        frozen = ["[GPU] 0.00 fps (5047 flips)"] * 2
        self.assertEqual(state(S.healthy() + frozen, {"id": "no_hang"}), "FAIL")

    def test_early_exit_fails_survives_duration(self):
        ctx = checks.Ctx(ended_by="exit", exit_code=0, duration_s=3, planned_s=60)
        self.assertEqual(state(S.healthy(), {"id": "survives_duration"}, ctx), "FAIL")

    def test_window_never_opened_fails(self):
        self.assertEqual(state(["[D3D11] 60.0 fps, 1 draws, 1 tris, 1 clears in 10.0 s"], {"id": "window_opened"}), "FAIL")

    def test_fps_too_low_fails(self):
        self.assertEqual(state(S.healthy(fps=12), {"id": "fps_median_min", "value": 30}), "FAIL")
        self.assertEqual(state(S.BOOT + S.fps_lines([60, 5, 5, 60]), {"id": "fps_p10_min", "value": 30}), "FAIL")

    def test_fps_stall_fails(self):
        self.assertEqual(state(S.fps_lines([60, 10, 10, 10, 60]), {"id": "fps_no_stall", "below": 20, "min_seconds": 20}), "FAIL")

    def test_open_loop_fails_and_ignore_works(self):
        self.assertEqual(state(S.healthy() + S.OPEN_LOOP, {"id": "max_opens_per_file", "value": 400}), "FAIL")
        self.assertEqual(state(S.healthy() + S.OPEN_LOOP,
                               {"id": "max_opens_per_file", "value": 400, "ignore": ["xmu0_6"]}), "PASS")

    def test_known_unimpl_sites_of_the_eu_au_executable_pass(self):
        eu = [l.replace("0x00207A68", "0x00207DE8").replace("0x00207A79", "0x00207DF9") for l in S.healthy()]
        self.assertEqual(state(eu, {"id": "unimpl_known"}), "PASS")

    def test_unknown_unimpl_fails(self):
        self.assertEqual(state(S.healthy() + S.UNKNOWN_UNIMPL, {"id": "unimpl_known"}), "FAIL")

    def test_new_failed_open_warns_or_fails_by_severity(self):
        self.assertEqual(state(S.healthy() + S.NEW_FAILED_OPEN, {"id": "failed_opens_known"}), "WARN")
        self.assertEqual(state(S.healthy() + S.NEW_FAILED_OPEN, {"id": "failed_opens_known", "severity": "fail"}), "FAIL")

    def test_underruns_warn(self):
        self.assertEqual(state(S.healthy() + S.UNDERRUN, {"id": "max_underruns", "value": 0}), "WARN")


class UnknownIsNeverHealthy(unittest.TestCase):
    def test_no_samples_blocks_fps_checks(self):
        for spec in ({"id": "fps_median_min", "value": 30}, {"id": "fps_p10_min", "value": 30},
                     {"id": "fps_no_stall"}, {"id": "gpu_unhandled_max", "value": 500}):
            self.assertEqual(state(S.BOOT[:3], spec), "BLOCKED", spec)

    def test_empty_log_blocks_crash_check(self):
        self.assertEqual(state([], {"id": "no_crash"}), "BLOCKED")

    def test_adhoc_log_cannot_prove_survival(self):
        self.assertEqual(state(S.healthy(), {"id": "survives_duration"}), "BLOCKED")

    def test_screenshot_checks_block_without_shots(self):
        self.assertEqual(state(S.healthy(), {"id": "screenshot_not_black"}), "BLOCKED")

    def test_regression_blocks_without_baseline(self):
        self.assertEqual(state(S.healthy(), {"id": "fps_regression"}), "BLOCKED")

    def test_a_check_that_raises_is_blocked_not_pass(self):
        res = checks.evaluate(logparse.parse_text(iter(S.healthy())), [{"id": "fps_median_min"}], checks.Ctx())
        self.assertEqual(res[0]["state"], "BLOCKED")


class Milestones(unittest.TestCase):
    def test_reached_and_missing(self):
        ms = [("win", r"window open")]
        self.assertEqual(state(S.healthy(), {"id": "milestone", "name": "win"}, ms=ms), "PASS")
        self.assertEqual(state(S.healthy(), {"id": "milestone", "name": "ghost"}, ms=ms), "NOT_REACHED")

    def test_missing_milestone_is_partial_not_pass(self):
        _, v = run(S.healthy(), [{"id": "no_crash"}, {"id": "milestone", "name": "ghost"}])
        self.assertEqual(v, "PARTIAL")


class Regression(unittest.TestCase):
    def test_baseline_compare(self):
        ctx = checks.Ctx(baseline={"fps_median": 60.0})
        self.assertEqual(state(S.healthy(fps=58), {"id": "fps_regression", "max_drop_pct": 10}, ctx), "PASS")
        self.assertEqual(state(S.healthy(fps=45), {"id": "fps_regression", "max_drop_pct": 10}, ctx), "FAIL")


class Verdicts(unittest.TestCase):
    def test_precedence(self):
        def v(*states):
            return checks.verdict([{"state": s} for s in states])
        self.assertEqual(v("PASS", "PASS"), "COMPLETED")
        self.assertEqual(v("PASS", "WARN"), "COMPLETED_WITH_WARNINGS")
        self.assertEqual(v("PASS", "NOT_REACHED"), "PARTIAL")
        self.assertEqual(v("PASS", "BLOCKED", "NOT_REACHED"), "BLOCKED")
        self.assertEqual(v("FAIL", "BLOCKED", "NOT_REACHED", "WARN"), "FAILED")
        self.assertEqual(v(), "NOT_VERIFIED")
        self.assertEqual(checks.verdict([{"state": "FAIL"}], cancelled=True), "CANCELLED")

    def test_validate_specs_reports_all_errors(self):
        errs = checks.validate_specs([{"id": "nope"}, {"id": "fps_median_min"}, {"id": "milestone"}])
        self.assertEqual(len(errs), 3)


class Screenshots(unittest.TestCase):
    def setUp(self):
        try:
            from PIL import Image  # noqa: F401
        except ImportError:
            self.skipTest("Pillow not installed")

    def _png(self, d, name, fill, edge=None):
        from PIL import Image
        im = Image.new("RGB", (64, 48), fill)
        if edge:
            for y in range(48):
                im.putpixel((0, y), edge)
        p = Path(d) / name
        im.save(p)
        return p

    def test_black_and_edge(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            black = self._png(d, "b.png", (0, 0, 0))
            lit = self._png(d, "l.png", (90, 80, 70))
            edge = self._png(d, "e.png", (90, 80, 70), edge=(255, 255, 255))
            self.assertEqual(state(S.healthy(), {"id": "screenshot_not_black"}, checks.Ctx(screenshots=[black])), "FAIL")
            self.assertEqual(state(S.healthy(), {"id": "screenshot_not_black"}, checks.Ctx(screenshots=[lit])), "PASS")
            self.assertEqual(state(S.healthy(), {"id": "screenshot_not_black"}, checks.Ctx(screenshots=[black, lit])), "WARN")
            self.assertEqual(state(S.healthy(), {"id": "screenshot_edge_clean"}, checks.Ctx(screenshots=[lit])), "PASS")
            self.assertEqual(state(S.healthy(), {"id": "screenshot_edge_clean"}, checks.Ctx(screenshots=[edge])), "FAIL")


if __name__ == "__main__":
    unittest.main()


class BlackFloor(unittest.TestCase):
    def shots(self, tmp, pct_black, names=("t0045.png", "t0070.png", "t0100.png")):
        from PIL import Image
        out = []
        for n in names:
            im = Image.new("RGB", (100, 100), (90, 90, 90))
            for y in range(50, 50 + int(22 * pct_black / 100.0)):          # inside the default band 50-72%
                for x in range(100):
                    im.putpixel((x, y), (0, 0, 0))
            p = Path(tmp) / n
            im.save(p)
            out.append(p)
        return out

    def run_check(self, tmp, pct, **p):
        shots = self.shots(tmp, pct)
        return checks.CHECKS["screenshot_black_floor"]({}, p, checks.Ctx(screenshots=shots))

    def test_healthy_ground_passes(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, 0, from_s=70)["state"], checks.PASS)

    def test_big_black_ground_fails(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, 35, from_s=70, max_pct=5)["state"], checks.FAIL)

    def test_median_ignores_one_black_fade_but_not_a_broken_scene(self):
        from PIL import Image
        with tempfile.TemporaryDirectory() as d:
            shots = self.shots(d, 0, names=("t0075.png", "t0085.png", "t0095.png"))
            Image.new("RGB", (100, 100), (0, 0, 0)).save(shots[0])          # a fade-in on the first shot only
            ok = checks.CHECKS["screenshot_black_floor"]({}, {"from_s": 70, "agg": "median"}, checks.Ctx(screenshots=shots))
            self.assertEqual(ok["state"], checks.PASS)
            mx = checks.CHECKS["screenshot_black_floor"]({}, {"from_s": 70}, checks.Ctx(screenshots=shots))
            self.assertEqual(mx["state"], checks.FAIL)                      # max would have cried wolf
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, 35, from_s=70, agg="median")["state"], checks.FAIL)

    def test_early_shots_are_ignored_and_none_left_is_blocked(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_check(d, 90, from_s=500)["state"], checks.BLOCKED)
            self.assertEqual(self.run_check(d, 90, from_s=100)["state"], checks.FAIL)   # only t0100 counts


