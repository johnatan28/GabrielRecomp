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

    def test_fps_readback_and_present_breakdown(self):
        from vhlib import report
        old = "[D3D11] 30.5 fps, 5 draws, 10 tris, 1 clears in 10.0 s | per frame ms: draw 1.02 (tex 0.20) clear 0.02 sync 17.20"
        new = old + " | readback 13.25 present 2.10 busy flips 7"
        facts = parse([new.replace("30.5 fps", "40.0 fps"), new])
        a, b = parse([old, new])["fps_samples"]
        self.assertEqual((a["sync_ms"], a["readback_ms"], a["present_ms"], a["busy_flips"]), (17.20, None, None, None))
        self.assertEqual((b["sync_ms"], b["readback_ms"], b["present_ms"], b["busy_flips"]), (17.20, 13.25, 2.10, 7))
        self.assertTrue(any("30.5 FPS" in line and "readback 13.25" in line for line in report.findings(facts)))

    def test_fps_distinguishes_dxgi_call_time_from_total_presentation(self):
        from vhlib import report
        prior = ("[D3D11] 24.0 fps, 5 draws, 10 tris, 1 clears in 10.0 s"
                 " | per frame ms: draw 1.02 (tex 0.20) clear 0.02 sync 26.08"
                 " | readback 0.04 present 26.03 busy flips 180")
        measured = prior + " | dxgi present 25.50 calls 240"
        no_call = prior + " | dxgi present 0.00 calls 0"
        for line, expected in ((prior, (None, None)), (measured, (25.50, 240)),
                               (no_call, (0.0, 0)), (prior + " | dxgi present 0.00 calls 240", (0.0, 240))):
            with self.subTest(expected=expected):
                facts = parse([line])
                row = facts["fps_samples"][0]
                self.assertEqual((row["present_ms"], row["dxgi_present_ms"], row["dxgi_present_calls"]),
                                 (26.03, *expected))
                summary = "\n".join(report.findings(facts))
                if expected[1]:
                    self.assertIn(f"DXGI Present {expected[0]:.2f} ms/flip ({expected[1]} calls)", summary)
                else:
                    self.assertNotIn("DXGI Present", summary)

    def test_fps_line_of_the_current_back_end_keeps_its_times(self):
        # verbatim from a 0.2.0 candidate log: fields after `calls` once silenced every time in the row
        line = ("[D3D11] 120.0 fps, 243600 draws, 49347600 tris, 2400 clears in 10.0 s | rc 0 ffp 227400 vsh 16200 (progs 1, failed 0)"
                " | offscreen-last flips 0 | tex new 0 changed 0 | per frame ms: draw 0.62 (tex 0.10) clear 0.01 sync 0.45"
                " | readback 0.09 present 0.36 busy flips 600 | dxgi present 0.33 calls 1200"
                " | ps spec 243600 (built 13, failed 0) | gpu 7.64 ms in 1200 frames")
        row = parse([line])["fps_samples"][0]
        self.assertEqual((row["sync_ms"], row["readback_ms"], row["present_ms"], row["busy_flips"]), (0.45, 0.09, 0.36, 600))
        self.assertEqual((row["dxgi_present_ms"], row["dxgi_present_calls"]), (0.33, 1200))

    def test_gpu_and_driver_of_the_log(self):
        from vhlib import report
        facts = parse(["[D3D11] GPU: AMD Radeon RX 6600 (1002:73FF), driver 32.0.21045.29003, 8176 MB"])
        self.assertEqual(facts["gpu"], "AMD Radeon RX 6600 (1002:73FF), driver 32.0.21045.29003, 8176 MB")
        self.assertIn("GPU: AMD Radeon RX 6600", report.render_triage(facts, [], "x"))
        self.assertIsNone(parse(["[GPU]   of those on the back end's GPU: 3400"])["gpu"])

    def test_d3d11_validation_messages_are_a_finding(self):
        from vhlib import report
        facts = parse(["[D3D11] validation 365 x1 severity 1: Draw: topology is not valid.",
                       "[D3D11] validation 365 x2 severity 1: Draw: topology is not valid.",
                       "[D3D11] validation 341 x1 severity 1: Draw: no vertex shader."])
        self.assertEqual(facts["d3d_validation"], {"365": "Draw: topology is not valid.", "341": "Draw: no vertex shader."})
        self.assertTrue(any("2 kind(s)" in x and "topology" in x for x in report.findings(facts)))

    def test_lost_gpu_counts_as_a_crash(self):
        # the game keeps running at 60 fps in the log while the picture is frozen
        from vhlib import checks
        facts = parse(["[D3D11] Present failed 0x887A0005, device 0x887A0006: the picture stops here", *S.fps_lines([60, 60])])
        self.assertEqual([(c["kind"], c["line"]) for c in facts["crashes"]], [("gpu_lost", 1)])
        self.assertIn("0x887A0006", facts["crashes"][0]["text"])
        self.assertEqual(checks.c_no_crash(facts, {}, checks.Ctx())["state"], checks.FAIL)

    def test_frozen_picture_is_found_while_the_log_keeps_growing(self):
        """VH-016: the game waited for ever, the music and the log went on, and the flip count stood still."""
        facts = parse(["[GPU] 60.00 fps (4880 flips)", "[GPU] 15.08 fps (5047 flips)", "[GPU] 0.00 fps (5047 flips)",
                       "  [READ] from=0x000F85FE want=110592 got=110592", "[GPU] 0.00 fps (5047 flips)",
                       "[GPU] 0.00 fps (5047 flips)"])
        self.assertEqual(facts["frozen"], {"line": 3, "flips": 5047, "reports": 3})

    def test_one_long_load_or_the_boot_is_not_a_frozen_picture(self):
        self.assertIsNone(parse(["[GPU] 0.00 fps (0 flips)"] * 3)["frozen"])
        self.assertIsNone(parse(["[GPU] 60.00 fps (900 flips)", "[GPU] 0.00 fps (900 flips)", "[GPU] 9.00 fps (990 flips)",
                                 "[GPU] 0.00 fps (990 flips)", "[GPU] 60.00 fps (1590 flips)"])["frozen"])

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
