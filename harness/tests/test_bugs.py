import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import bugs, checks, runner  # noqa: E402
from vhlib.common import HarnessError, write_json  # noqa: E402


class BugRegistry(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        p = mock.patch.object(bugs, "BUGS", self.root / "bugs")
        p.start()
        self.addCleanup(p.stop)

    def fake_run(self, name, verdict="COMPLETED", level="L2", scenario="s1", bug="VH-001", started="2026-12-04T10:00:00"):
        d = self.root / "runs" / name
        write_json(d / "result.json", {"verdict": verdict, "checks": []})
        write_json(d / "run_manifest.json", {"run_id": name, "level": level, "scenario": scenario, "bug": bug,
                                             "started_utc": started})
        return d

    def make_bug(self, repro=True):
        p = bugs.new_bug("something broke", "audio", "no music")
        if repro:
            text = p.read_text()
            text = text.replace('repro_scenario = ""', 'repro_scenario = "s1"')
            text += '\n[[detector]]\nid = "no_crash"\n'
            p.write_text(text)
        return bugs.load_bug("VH-001")

    def test_ids_are_sequential_and_file_loads(self):
        a = bugs.new_bug("one", "gpu", "x")
        b = bugs.new_bug("two", "gpu", "y")
        self.assertEqual((a.stem, b.stem), ("VH-001", "VH-002"))
        self.assertEqual(bugs.load_bug("VH-002")["status"], "open")

    def test_bad_input_rejected(self):
        with self.assertRaises(HarnessError):
            bugs.new_bug('has "quote"', "gpu", "x")
        with self.assertRaises(HarnessError):
            bugs.new_bug("ok", "nonsense-area", "x")
        for bad in ("../VH-001", "VH-1", "vh-001", "VH-001.toml"):
            with self.assertRaises(HarnessError):
                bugs.load_bug(bad)

    def test_verified_requires_a_real_completed_run_of_this_bug(self):
        self.make_bug()
        bugs.set_status("VH-001", "fix-unverified", reason="fixed in abc123")
        with self.assertRaises(HarnessError):                      # no evidence
            bugs.set_status("VH-001", "verified")
        for kw in ({"verdict": "FAILED"}, {"verdict": "PARTIAL"}, {"verdict": "COMPLETED_WITH_WARNINGS"},
                   {"level": "L0"}, {"bug": "VH-009"}):
            run = self.fake_run("r", **kw)
            with self.assertRaises(HarnessError, msg=str(kw)):
                bugs.set_status("VH-001", "verified", run, no_control=True, reason="no baseline")
        bugs.set_status("VH-001", "verified", self.fake_run("good"), no_control=True, reason="no baseline")
        b = bugs.load_bug("VH-001")
        self.assertEqual(b["status"], "verified")
        self.assertEqual(b["history"][-1]["run"], "good")
        self.assertEqual([h["to"] for h in b["history"]], ["fix-unverified", "verified"])

    def test_verified_needs_a_failing_control_run(self):
        self.make_bug()
        good = self.fake_run("good", started="2026-12-04T12:00:00")
        with self.assertRaises(HarnessError):                      # neither control nor explicit waiver
            bugs.set_status("VH-001", "verified", good)
        with self.assertRaises(HarnessError):                      # waiver without a reason
            bugs.set_status("VH-001", "verified", good, no_control=True)
        for name, kw in (("c-pass", {"verdict": "COMPLETED"}), ("c-fake", {"verdict": "FAILED", "level": "L0"}),
                         ("c-other-bug", {"verdict": "FAILED", "bug": "VH-009"}),
                         ("c-other-scn", {"verdict": "FAILED", "scenario": "s2"}),
                         ("c-newer", {"verdict": "FAILED", "started": "2026-12-05T00:00:00"})):
            ctl = self.fake_run(name, **kw)
            with self.assertRaises(HarnessError, msg=name):
                bugs.set_status("VH-001", "verified", good, control_dir=ctl)
        ctl = self.fake_run("c-ok", verdict="FAILED", started="2026-12-04T08:00:00")
        bugs.set_status("VH-001", "verified", good, control_dir=ctl)
        self.assertEqual(bugs.load_bug("VH-001")["history"][-1]["control"], "c-ok")

    def test_cannot_verify_a_bug_with_no_repro_or_detectors(self):
        self.make_bug(repro=False)
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "verified", self.fake_run("good"), no_control=True, reason="x")

    def test_fix_and_wontfix_need_a_reason(self):
        self.make_bug()
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "fix-unverified")
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "wontfix", reason="  ")

    def test_reopen_needs_a_failed_run(self):
        self.make_bug()
        bugs.set_status("VH-001", "verified", self.fake_run("good"), no_control=True, reason="r")
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "open")
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "open", self.fake_run("ok2"))
        bugs.set_status("VH-001", "open", self.fake_run("bad", verdict="FAILED"))
        self.assertEqual(bugs.load_bug("VH-001")["status"], "open")

    def test_perceptual_bug_needs_a_human_even_with_a_clean_run_and_control(self):
        p = Path(self.make_bug()["_path"])
        p.write_text(p.read_text().replace("needs_human = false", "needs_human = true"))
        run = self.fake_run("good", started="2026-12-04T12:00:00")
        ctl = self.fake_run("ctl", verdict="FAILED", started="2026-12-04T08:00:00")
        # run and control are both valid, so the ONLY thing missing is the human's word
        with self.assertRaises(HarnessError) as cm:
            bugs.set_status("VH-001", "verified", run, control_dir=ctl)
        self.assertIn("needs_human", str(cm.exception))
        bugs.set_status("VH-001", "verified", run, reason="johnatan listened, build 20a174e, no crackle",
                        control_dir=ctl)
        self.assertIn("johnatan", bugs.load_bug("VH-001")["history"][-1]["reason"])

    def test_same_status_and_unknown_status_rejected(self):
        self.make_bug()
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "open")
        with self.assertRaises(HarnessError):
            bugs.set_status("VH-001", "done")


class CommittedContent(unittest.TestCase):
    """The scenarios, profiles and bugs that ship in the repo must all be valid contracts."""

    def test_every_scenario_validates(self):
        names = runner.list_scenarios()
        self.assertTrue(names)
        for n in names:
            runner.load_scenario(n)

    def test_every_bug_loads_and_references_real_things(self):
        scenarios = set(runner.list_scenarios())
        real = bugs.BUGS
        self.assertTrue(real.exists())
        for b in bugs.list_bugs():
            loaded = bugs.load_bug(b["id"])
            if loaded.get("repro_scenario"):
                self.assertIn(loaded["repro_scenario"], scenarios, b["id"])
            self.assertEqual(checks.validate_specs(bugs.detectors(loaded)), [], b["id"])
            self.assertIn(loaded["area"], bugs.AREAS, b["id"])

    def test_profiles_have_no_save_dir_and_only_allowed_vars(self):
        import re
        for name, p in runner.load_profiles().items():
            for k in p.get("env", {}):
                self.assertRegex(k, r"^(RECOMP_|VH_)[A-Z0-9_]+$", name)
                self.assertNotEqual(k, "RECOMP_SAVE_DIR", name)
            self.assertTrue(re.match(r"^[a-z][a-z0-9]*$", name))


if __name__ == "__main__":
    unittest.main()
