import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import checks, runner  # noqa: E402


class RunPlaceholder(unittest.TestCase):
    def test_run_placeholder_points_into_the_run_folder(self):
        save = Path("C:/x/runs/r1/save")
        env = runner.build_env({"env": {"RECOMP_AUDIO_WAV": "{run}/audio.wav"}}, "dev", save, host={})
        self.assertEqual(env["RECOMP_AUDIO_WAV"], str(save.parent) + "/audio.wav")
        self.assertEqual(env["RECOMP_SAVE_DIR"], str(save))


class AudioCheck(unittest.TestCase):
    def check(self, audio):
        return checks.CHECKS["audio_one_ear"]({}, {}, checks.Ctx(audio=audio))

    def test_no_wav_is_blocked_not_passed(self):
        self.assertEqual(self.check(None)["state"], checks.BLOCKED)

    def test_clean_wav_passes_and_one_ear_stretch_fails(self):
        clean = {"duration_s": 10.0, "channels": {"L": {"clicks": 0}, "R": {"clicks": 1}}, "asymmetric": []}
        self.assertEqual(self.check(clean)["state"], checks.PASS)
        bad = dict(clean, asymmetric=[{"channel": "R", "from_s": 90, "to_s": 98, "clicks": 1458}])
        r = self.check(bad)
        self.assertEqual(r["state"], checks.FAIL)
        self.assertIn("R 90-98s", r["detail"])


if __name__ == "__main__":
    unittest.main()
