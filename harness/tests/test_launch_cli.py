"""Safety gate coverage through public CLI entry points; no real process is started."""
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import vh
from vhlib import runner


class LaunchCLI(unittest.TestCase):
    def setUp(self):
        # The gate admits only builds with the isolation marker; these tests are about an old build,
        # and must never reach a real launch even when the checkout's own build is a new one.
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        old = Path(tmp.name) / "old.exe"
        old.write_bytes(b"MZ old build")
        patch = mock.patch.object(runner, "DEFAULT_EXE", old)
        patch.start()
        self.addCleanup(patch.stop)

    def test_expected_blocked_fixture_cannot_report_launch_success(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "fixture.toml").write_text(
                'id = "fixture"\nduration_s = 2\nprofile = "dev"\nexpect_verdict = "BLOCKED"\n',
                encoding="utf-8")
            with mock.patch.object(runner, "SCENARIOS", root), \
                 mock.patch.object(runner, "RUNS", root / "runs"), \
                 mock.patch.object(runner, "git_state", return_value={"commit": None, "dirty": None}), \
                 mock.patch.object(runner, "append_ledger"), \
                 contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(vh.main(["run", "fixture"]), 3)

    def test_launch_commands_fail_closed_but_listing_remains_available(self):
        with tempfile.TemporaryDirectory() as tmp, \
             mock.patch.object(runner, "RUNS", Path(tmp)), \
             mock.patch.object(runner, "git_state", return_value={"commit": None, "dirty": None}), \
             mock.patch.object(runner, "append_ledger"), \
             mock.patch.object(runner.subprocess, "Popen") as popen, \
             mock.patch.object(vh.bugs, "load_bug", return_value={"repro_scenario": "boot-menu"}), \
             mock.patch.object(vh.bugs, "detectors", return_value=[]):
            for args, expected in ((["run", "boot-menu", "--exe", "old.exe"], 3),
                                   (["bug", "verify", "VH-001", "--exe", "old.exe"], 3),
                                   (["session", "start", "unsafe", "--exe", "old.exe"], 1),
                                   (["play", "--seed", ""], 1)):
                with self.subTest(args=args), contextlib.redirect_stdout(io.StringIO()) as out, \
                     contextlib.redirect_stderr(io.StringIO()) as err:
                    self.assertEqual(vh.main(args), expected)
                    self.assertIn("partition", (out.getvalue() + err.getvalue()).lower())
            with contextlib.redirect_stdout(io.StringIO()) as out:
                self.assertEqual(vh.main(["scenarios"]), 0)
            self.assertIn("boot-menu", out.getvalue())
            popen.assert_not_called()


if __name__ == "__main__":
    unittest.main()
