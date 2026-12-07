import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import runner, session  # noqa: E402
from vhlib.common import HarnessError  # noqa: E402

FAKE = str(Path(__file__).resolve().parent / "fake_game.py")
CMD = [sys.executable, FAKE, "ok", "120"]


class Session(unittest.TestCase):
    def test_partition_preflight_blocks_injected_command(self):
        with mock.patch.object(session.subprocess, "Popen") as popen:
            with self.assertRaisesRegex(HarnessError, "(?i)partition"):
                session.start("unsafe", exe_cmd=["arbitrary.exe"], preflight=False, sessions_dir=self.sd)
        self.assertFalse((self.sd / "unsafe").exists())
        popen.assert_not_called()

    def test_play_blocks_before_gui_or_launch(self):
        unmarked = Path(self.tmp.name) / "unmarked.exe"
        unmarked.write_bytes(b"MZ old build")
        with mock.patch.object(session, "bring_to_front") as gui, \
                mock.patch.object(runner, "DEFAULT_EXE", unmarked), \
                mock.patch.object(session.subprocess, "Popen") as popen:
            with self.assertRaisesRegex(HarnessError, "(?i)partition"):
                session.play(seed=None)
        gui.assert_not_called()
        popen.assert_not_called()

    def setUp(self):
        if self._testMethodName not in ("test_partition_preflight_blocks_injected_command", "test_play_blocks_before_gui_or_launch"):
            gate = mock.patch.object(runner, "partition_preflight")
            gate.start()
            self.addCleanup(gate.stop)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.sd = Path(self.tmp.name) / "s"
        root = mock.patch.object(session, "ROOT", Path(self.tmp.name))
        root.start()
        self.addCleanup(root.stop)
        self.pids = []
        self.spawned = []
        self.addCleanup(self.cleanup)
        p = mock.patch.object(runner, "running_instances", side_effect=lambda image=runner.IMAGE: list(self.pids))
        p.start()
        self.addCleanup(p.stop)

    def cleanup(self):
        for pid in self.spawned:
            runner.kill_tree(pid)
        import time
        time.sleep(0.5)

    def start(self, name="t1", **kw):
        kw.setdefault("preflight", False)
        st = session.start(name, exe_cmd=CMD, sessions_dir=self.sd, **kw)
        self.pids.append(st["pid"])
        self.spawned.append(st["pid"])
        return st

    def test_start_isolates_env_and_save(self):
        st = self.start()
        self.assertEqual(st["env"]["RECOMP_SAVE_DIR"], "<session>\\save")
        self.assertTrue(st["env"]["RECOMP_PAD_LIVE"].endswith("pad_live.txt") or "<session>" in st["env"]["RECOMP_PAD_LIVE"])
        self.assertTrue((self.sd / "t1" / "save").is_dir())

    def test_duplicate_name_and_bad_names_rejected(self):
        self.start()
        with self.assertRaises(HarnessError):
            session.start("t1", exe_cmd=CMD, sessions_dir=self.sd, preflight=False)
        for bad in ("../x", "a/b", ""):
            with self.assertRaises(HarnessError):
                session.start(bad, exe_cmd=CMD, sessions_dir=self.sd, preflight=False)

    def test_busy_game_blocks_start(self):
        with mock.patch.object(runner, "running_instances", return_value=[999]):
            with self.assertRaises(HarnessError):
                session.start("busy", exe_cmd=CMD, sessions_dir=self.sd)
        with mock.patch.object(runner, "running_instances", return_value=None):
            with self.assertRaises(HarnessError):
                session.start("unk", exe_cmd=CMD, sessions_dir=self.sd)

    def test_press_appends_lines_and_validates(self):
        self.start()
        self.assertEqual(session.press("t1", ["lup:2000", "a+x:150", "start"], self.sd), 3)
        self.assertEqual((self.sd / "t1" / "pad_live.txt").read_text().split(), ["lup:2000", "a+x:150", "start"])
        for bad in (["fire"], ["a:999999"], ["a;b"], ["../a"], ["a:1:2"]):
            with self.assertRaises(HarnessError, msg=str(bad)):
                session.press("t1", bad, self.sd)
        self.assertEqual((self.sd / "t1" / "pad_live.txt").read_text().count("\n"), 3)   # bad ones wrote nothing

    def test_press_on_dead_session_fails(self):
        self.start()
        self.pids.clear()
        with self.assertRaises(HarnessError):
            session.press("t1", ["a"], self.sd)

    def test_stop_kills_only_its_pid_and_save_as_copies(self):
        st = self.start()
        (self.sd / "t1" / "save" / "UDATA" / "56550029").mkdir(parents=True)
        (self.sd / "t1" / "save" / "UDATA" / "56550029" / "SaveMeta.xbx").write_bytes(b"x")
        target = session.ROOT / "logs" / "save_backup_unittest"
        target.parent.mkdir(parents=True, exist_ok=True)
        self.addCleanup(lambda: shutil.rmtree(target, ignore_errors=True))
        with mock.patch.object(runner, "kill_tree", wraps=runner.kill_tree) as k:
            self.pids.clear()                 # pretend it is already dead so stop does not spin
            msg = session.stop("t1", "save_backup_unittest", self.sd)
        self.assertIn("save copied", msg)
        self.assertTrue((target / "56550029" / "SaveMeta.xbx").exists())
        with self.assertRaises(HarnessError):   # never overwrite a save
            session.stop("t1", "save_backup_unittest", self.sd)
        with self.assertRaises(HarnessError):   # name must be a save_backup_*
            session.stop("t1", "evil", self.sd)
        runner.kill_tree(st["pid"])
        k.assert_not_called()

    def test_seed_is_copied_and_must_be_inside_repo(self):
        seed = session.ROOT / "logs" / "harness" / "_sess_seed"
        (seed / "56550029").mkdir(parents=True, exist_ok=True)
        (seed / "56550029" / "a.xbx").write_bytes(b"1")
        self.addCleanup(lambda: shutil.rmtree(seed, ignore_errors=True))
        self.start(seed="logs/harness/_sess_seed")
        self.assertTrue((self.sd / "t1" / "save" / "UDATA" / "56550029" / "a.xbx").exists())
        self.assertTrue((seed / "56550029" / "a.xbx").exists())
        with self.assertRaises(HarnessError):
            session.start("t2", seed="../outside", exe_cmd=CMD, sessions_dir=self.sd, preflight=False)

    def test_status_reports_log_facts(self):
        self.start()
        import time
        time.sleep(1.0)
        txt = session.status("t1", self.sd)
        self.assertIn("RUNNING", txt)


if __name__ == "__main__":
    unittest.main()
