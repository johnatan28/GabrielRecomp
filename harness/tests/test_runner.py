"""Runner tests: REAL child processes (tests/fake_game.py) in a temp workspace. L0 level: they prove the
runner's process handling and verdict wiring, not the game (the manifest says level L0 for these)."""
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import runner  # noqa: E402
from vhlib.common import HarnessError, read_json  # noqa: E402

FAKE = str(Path(__file__).resolve().parent / "fake_game.py")

SCN = """
id = "t-{name}"
description = "test"
profile = "dev"
duration_s = {dur}
stall_secs = {stall}
{extra}
[[milestone]]
name = "window"
regex = "framebuffer window open"
[[check]]
id = "window_opened"
[[check]]
id = "no_crash"
[[check]]
id = "no_bugcheck"
[[check]]
id = "no_wild_icall"
[[check]]
id = "no_hang"
[[check]]
id = "survives_duration"
[[check]]
id = "max_opens_per_file"
value = 400
[[check]]
id = "milestone"
name = "window"
"""


def _alive(pid: int) -> bool:
    return pid in (runner.running_instances("python.exe") or [])


class RunnerBase(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        for name, value in (("ROOT", self.root), ("append_ledger", mock.Mock())):
            patcher = mock.patch.object(runner, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.scn_dir = self.root / "scenarios"
        self.scn_dir.mkdir()
        self.runs = self.root / "runs"
        p = mock.patch.object(runner, "SCENARIOS", self.scn_dir)
        p.start()
        self.addCleanup(p.stop)

    def scenario(self, name="a", dur=3, stall=60, extra=""):
        (self.scn_dir / f"t-{name}.toml").write_text(SCN.format(name=name, dur=dur, stall=stall, extra=extra),
                                                     encoding="utf-8")
        return f"t-{name}"

    def run_fake(self, scn, mode="ok", secs=30, **kw):
        kw.setdefault("preflight", False)
        kw.setdefault("shots", False)
        with mock.patch.object(runner, "partition_preflight"):
            return runner.run_scenario(scn, exe_cmd=[sys.executable, FAKE, mode, str(secs)], runs_dir=self.runs, **kw)

    def manifest(self, res):
        return read_json(Path(res["dir"]) / "run_manifest.json")

    def failed_ids(self, res):
        return {c["id"] for c in res["checks"] if c["state"] == "FAIL"}


class Verdicts(RunnerBase):
    def test_healthy_run_completes_and_is_stopped_by_harness(self):
        res = self.run_fake(self.scenario("ok", dur=3))
        self.assertEqual(res["verdict"], "COMPLETED", res["checks"])
        self.assertEqual(res["ended_by"], "duration")
        m = self.manifest(res)
        self.assertEqual(m["level"], "L0")                      # a fake is never claimed as L2
        self.assertEqual(m["verdict"], "COMPLETED")
        for f in ("run.log", "facts.json", "result.json", "run_manifest.json", "summary.md"):
            self.assertTrue((Path(res["dir"]) / f).exists(), f)

    def test_crash_fails(self):
        res = self.run_fake(self.scenario("crash"), "crash")
        self.assertEqual(res["verdict"], "FAILED")
        self.assertIn("no_crash", self.failed_ids(res))
        self.assertIn("survives_duration", self.failed_ids(res))

    def test_early_clean_exit_still_fails(self):
        res = self.run_fake(self.scenario("early"), "early-exit")
        self.assertEqual(res["verdict"], "FAILED")
        self.assertEqual(res["ended_by"], "exit")

    def test_wild_icall_fails(self):
        res = self.run_fake(self.scenario("icall"), "icall")
        self.assertEqual(res["verdict"], "FAILED")
        self.assertIn("no_wild_icall", self.failed_ids(res))

    def test_bugcheck_fails(self):
        res = self.run_fake(self.scenario("bc"), "bugcheck")
        self.assertIn("no_bugcheck", self.failed_ids(res))

    def test_open_loop_fails(self):
        res = self.run_fake(self.scenario("loop"), "loop")
        self.assertIn("max_opens_per_file", self.failed_ids(res))

    def test_silent_process_is_detected_as_hang_and_killed(self):
        res = self.run_fake(self.scenario("hang", dur=30, stall=2), "hang", secs=60)
        self.assertEqual(res["ended_by"], "stalled")
        self.assertEqual(res["verdict"], "FAILED")
        self.assertFalse(_alive(self.manifest(res)["pid"]), "harness left the hung process running")

    def test_missing_milestone_is_partial(self):
        scn = self.scenario("ms")
        f = self.scn_dir / f"{scn}.toml"
        f.write_text(f.read_text().replace('regex = "framebuffer window open"', 'regex = "NEVER PRINTED"'))
        res = self.run_fake(scn)
        self.assertEqual(res["verdict"], "PARTIAL")


class Isolation(RunnerBase):
    def test_host_environment_does_not_leak(self):
        host = dict(os.environ, RECOMP_LEAK="1", VH_LEAK="1", RECOMP_SAVE_DIR="C:/real/save")
        res = self.run_fake(self.scenario("env", dur=3), "env", host_env=host)
        log = (Path(res["dir"]) / "run.log").read_text(errors="replace")
        self.assertNotIn("LEAK", log)
        self.assertNotIn("C:/real/save", log)
        self.assertIn("ENV RECOMP_PB_EXEC=1", log)                # profile applied
        env = self.manifest(res)["env"]
        self.assertNotIn("RECOMP_LEAK", env)
        self.assertEqual(env["RECOMP_SAVE_DIR"], "<run>\\save")           # isolated under the run dir, portable

    def test_manifest_records_only_allowed_variables(self):
        res = self.run_fake(self.scenario("env2", dur=3), "ok", host_env=dict(os.environ, SECRET_TOKEN="x"))
        for k in self.manifest(res)["env"]:
            self.assertRegex(k, r"^(RECOMP_|VH_|XBOX_)")

    def test_save_seed_is_copied_into_the_isolated_dir(self):
        seed = Path(runner.ROOT) / "logs" / "harness" / "_test_seed"
        (seed / "56550029").mkdir(parents=True, exist_ok=True)
        (seed / "56550029" / "SaveMeta.xbx").write_bytes(b"x")
        self.addCleanup(lambda: shutil.rmtree(seed, ignore_errors=True))
        res = self.run_fake(self.scenario("seed", dur=3, extra='save_seed = "logs/harness/_test_seed"'), "env")
        log = (Path(res["dir"]) / "run.log").read_text(errors="replace")
        self.assertIn("SEED_PRESENT True", log)
        self.assertTrue((seed / "56550029" / "SaveMeta.xbx").exists(), "the seed must be copied, never moved")

    def test_pad_script_and_mute_reach_the_child(self):
        res = self.run_fake(self.scenario("pad", dur=3, extra='pad = "1000:start"\nmute = true'), "env")
        log = (Path(res["dir"]) / "run.log").read_text(errors="replace")
        self.assertIn("RECOMP_PAD_SCRIPT=@", log)
        self.assertIn("ENV RECOMP_HEADLESS=1", log)
        self.assertEqual((Path(res["dir"]) / "pad.txt").read_text().strip(), "1000:start")
        m = self.manifest(res)
        self.assertEqual(m["env"]["RECOMP_PAD_SCRIPT"], "@<run>\\pad.txt")
        self.assertEqual(m["pad_entries"], 1)

    def test_monkey_script_is_deterministic_and_never_pauses(self):
        extra = 'pad = "1000:start"\npad_monkey = { seed = 3, from_s = 1, to_s = 30 }'
        a = self.run_fake(self.scenario("mk1", dur=3, extra=extra), "ok")
        b = self.run_fake(self.scenario("mk2", dur=3, extra=extra), "ok")
        ta = (Path(a["dir"]) / "pad.txt").read_text()
        self.assertEqual(ta, (Path(b["dir"]) / "pad.txt").read_text())
        self.assertGreater(len(ta.splitlines()), 20)
        # only the explicit entry may press Start; generated play never does
        self.assertEqual(sum(1 for ln in ta.splitlines() if "start" in ln or "back" in ln), 1)


class Blocking(RunnerBase):
    def test_partition_preflight_blocks_real_exe_without_touching_seed(self):
        exe = self.root / "old.exe"
        exe.write_bytes(b"not executable")
        with mock.patch.object(runner, "git_state", return_value={"commit": None, "dirty": None}), \
                mock.patch.object(runner.subprocess, "Popen") as popen:
            res = runner.run_scenario(self.scenario("real", extra='save_seed = "logs/no-seed"'),
                                      exe=exe, preflight=False, runs_dir=self.runs)
        self.assertEqual(res["verdict"], "BLOCKED")
        self.assertIn("partition", self.manifest(res)["blocked_reason"].lower())
        self.assertFalse((Path(res["dir"]) / "save").exists())
        popen.assert_not_called()

    def test_partition_preflight_blocks_command_injection_even_when_disabled(self):
        with mock.patch.object(runner, "git_state", return_value={"commit": None, "dirty": None}), \
                mock.patch.object(runner, "append_ledger"), \
                mock.patch.object(runner.subprocess, "Popen") as popen:
            res = runner.run_scenario(self.scenario("unsafe"), exe_cmd=["arbitrary.exe"],
                                      preflight=False, runs_dir=self.runs)
        self.assertEqual(res["verdict"], "BLOCKED")
        self.assertIn("partition", self.manifest(res)["blocked_reason"].lower())
        self.assertFalse((Path(res["dir"]) / "save").exists())
        popen.assert_not_called()

    def test_other_instance_blocks_and_is_not_killed(self):
        with mock.patch.object(runner, "running_instances", return_value=[4242]), \
                mock.patch.object(runner, "kill_tree") as kill:
            res = self.run_fake(self.scenario("busy"), preflight=True)
        self.assertEqual(res["verdict"], "BLOCKED")
        kill.assert_not_called()
        self.assertIn("4242", self.manifest(res)["blocked_reason"])

    def test_unreadable_process_table_is_blocked_unknown(self):
        with mock.patch.object(runner, "running_instances", return_value=None):
            res = self.run_fake(self.scenario("unk"), preflight=True)
        self.assertEqual(res["verdict"], "BLOCKED")
        self.assertIn("BLOCKED_UNKNOWN", self.manifest(res)["blocked_reason"])

    def test_missing_exe_blocks_and_still_writes_manifest(self):
        res = runner.run_scenario(self.scenario("noexe"), exe=self.root / "nope.exe", runs_dir=self.runs,
                                  preflight=False)
        self.assertEqual(res["verdict"], "BLOCKED")
        self.assertTrue((Path(res["dir"]) / "run_manifest.json").exists())

    def test_missing_save_seed_blocks(self):
        res = self.run_fake(self.scenario("noseed", extra='save_seed = "logs/harness/does-not-exist"'))
        self.assertEqual(res["verdict"], "BLOCKED")

    def test_cancel_kills_child_and_reports_cancelled(self):
        calls = {"n": 0}
        real_sleep = runner.time.sleep

        def sleepy(s):
            calls["n"] += 1
            if calls["n"] == 6:
                raise KeyboardInterrupt
            real_sleep(s)
        with mock.patch.object(runner.time, "sleep", sleepy):
            res = self.run_fake(self.scenario("cancel", dur=30), "ok", secs=60)
        self.assertEqual(res["verdict"], "CANCELLED")
        self.assertFalse(_alive(self.manifest(res)["pid"]))


class ContractValidation(RunnerBase):
    def test_bad_scenarios_report_every_problem(self):
        bad = {"id": "x", "duration_s": 99999, "profile": "ghost", "env": {"PATH": "1", "RECOMP_SAVE_DIR": "C:/x"},
               "screenshots_at_s": [5000], "check": [{"id": "nope"}]}
        errs = runner.validate_scenario(bad, "x")
        self.assertGreaterEqual(len(errs), 5, errs)

    def test_invalid_scenario_file_raises(self):
        (self.scn_dir / "t-bad.toml").write_text('id = "t-bad"\nduration_s = 1\n', encoding="utf-8")
        with self.assertRaises(HarnessError):
            runner.load_scenario("t-bad")

    def test_path_traversal_ids_rejected(self):
        for bad in ("../x", "a/b", "..", ""):
            with self.assertRaises(HarnessError):
                runner.load_scenario(bad)

    def test_screenshot_failure_does_not_abort_the_run(self):
        def boom(_p):
            raise RuntimeError("no window")
        scn = self.scenario("shot", dur=4, extra="screenshots_at_s = [1]")
        res = self.run_fake(scn, shots=True, grab=boom)
        self.assertEqual(res["ended_by"], "duration")
        self.assertIn("shot_errors", self.manifest(res))


if __name__ == "__main__":
    unittest.main()
