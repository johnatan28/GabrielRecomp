import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import samples as S  # noqa: E402
from vhlib import logparse  # noqa: E402


def parse(lines, ms=None):
    return logparse.parse_text(iter(lines), ms)


class LogParse(unittest.TestCase):
    def test_healthy_log(self):
        f = parse(S.healthy())
        self.assertTrue(f["window_opened"])
        self.assertEqual(f["fps"]["count"], 6)
        self.assertEqual(f["fps"]["median"], 60.0)
        self.assertEqual(f["fps"]["covered_s"], 60.0)
        self.assertEqual(f["crashes"], [])
        self.assertEqual(f["bugchecks"], [])
        self.assertEqual(f["wild_icalls"], [])
        self.assertEqual(f["unimpl"], {"cli@00207A68": 1, "sti@00207A79": 1})
        self.assertEqual(f["gpu_unhandled"], {"methods": 277403678, "distinct": 441})
        self.assertEqual(f["contig_peak_kb"], 48852)
        self.assertIn("t:\\statcarry.dat -> 0xC0000034", f["file_failures"])
        # a successful open of a directory path is counted, not mistaken for a failure
        self.assertEqual(f["file_opens"]["\\device\\harddisk0\\partition1\\tdata"], 1)

    def test_empty_log_is_unknown_not_healthy(self):
        f = parse([])
        self.assertEqual(f["lines"], 0)
        self.assertIsNone(f["fps"])

    def test_crash_with_context(self):
        f = parse(S.healthy(2) + S.CRASH)
        self.assertEqual(len(f["crashes"]), 1)
        c = f["crashes"][0]
        self.assertEqual(c["kind"], "access_violation")
        self.assertEqual(len(c["context"]), 2)           # stops at the first non-indented line

    def test_stack_overflow(self):
        f = parse(S.STACK_OVERFLOW)
        self.assertEqual(f["crashes"][0]["kind"], "stack_overflow")

    def test_bugchecks(self):
        f = parse(S.BUGCHECK + S.BUGCHECK_EX)
        self.assertEqual([b["code"] for b in f["bugchecks"]], ["0x0000000A", "0x0000000A", "0x0000001E"])

    def test_wild_icall(self):
        f = parse(S.ICALL)
        self.assertEqual(f["wild_icalls"][0]["target"], "0xCCCCCCC0")
        self.assertEqual(f["wild_icalls"][0]["count"], 10)

    def test_watchdog(self):
        self.assertEqual(parse(S.WATCHDOG)["watchdog"], 300)

    def test_open_loop_counts(self):
        f = parse(S.OPEN_LOOP)
        self.assertEqual(f["file_opens"]["d:\\data\\sounds\\xmu0_6.xib"], 500)

    def test_milestones_first_hit_line(self):
        f = parse(S.healthy(), [("win", r"framebuffer window open"), ("never", r"NOPE")])
        self.assertEqual(f["milestones"], {"win": 2})

    def test_fps_stall_runs(self):
        f = parse(S.fps_lines([60, 12, 10, 60, 8]))
        runs = logparse.stalls(f["fps_samples"], 20)
        self.assertEqual(runs, [{"from_s": 10.0, "to_s": 30.0, "min_fps": 10.0},
                                {"from_s": 40.0, "to_s": 50.0, "min_fps": 8.0}])

    def test_underruns(self):
        f = parse(S.UNDERRUN)
        self.assertEqual(f["underruns"]["sdl2"], 3)
        self.assertEqual(f["underruns"]["host_starves"], 5)

    def test_binary_garbage_does_not_raise(self):
        # the kernel prints raw bytes; parse_file reads latin-1
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "x.txt"
            p.write_bytes(b"\xff\xfe\x80 garbage\r\n[CRASH] Access violation at RIP=0x1, fault addr=0x2 (read)\r\n")
            f = logparse.parse_file(p)
            self.assertEqual(len(f["crashes"]), 1)


class Hitches(unittest.TestCase):
    LINE = ("[HITCH] flip=123 dt=213.3 ms | in back end 12.5 (draw 10.1 of which tex 8.7, clear 0.4, sync 2.0) | outside 200.8"
            " | draws 40, tex new 12 changed 3, vsh programs built +2")

    def test_hitch_line_is_parsed_and_summarised_as_outside_the_renderer(self):
        from vhlib import report
        f = logparse.parse_text(iter(["boot", self.LINE, "more"]))
        self.assertEqual(len(f["hitches"]), 1)
        h = f["hitches"][0]
        self.assertEqual((h["line"], h["dt_ms"], h["outside_ms"], h["tex_new"], h["vsh_built"]), (2, 213.3, 200.8, 12, 2))
        self.assertTrue(any("OUTSIDE the renderer" in x for x in report.findings(f)))

    def test_garbage_hitch_line_is_ignored(self):
        f = logparse.parse_text(iter(["[HITCH] flip=x dt=oops"]))
        self.assertEqual(f["hitches"], [])


if __name__ == "__main__":
    unittest.main()
