import math
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import audio  # noqa: E402

FR = 8000


def write(path, left, right):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(FR)
        w.writeframes(b"".join(struct.pack("<hh", a, b) for a, b in zip(left, right)))


def tone(n, amp=3000, hz=220):
    return [int(amp * math.sin(2 * math.pi * hz * i / FR)) for i in range(n)]


class Audio(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.p = Path(self.tmp.name) / "t.wav"

    def test_clean_stereo_has_no_clicks(self):
        write(self.p, tone(FR * 5), tone(FR * 5, hz=330))
        r = audio.analyze(self.p)
        self.assertEqual(r["channels"]["L"]["clicks"], 0)
        self.assertEqual(r["channels"]["R"]["clicks"], 0)
        self.assertEqual(r["asymmetric"], [])

    def test_clicks_on_one_channel_only_are_flagged_on_that_channel(self):
        n = FR * 6
        left, right = tone(n), tone(n)
        for s in (2, 3):                              # seconds 2 and 3: 100 stray samples each on R
            for k in range(100):
                right[s * FR + 40 * k + 7] += 9000
        write(self.p, left, right)
        r = audio.analyze(self.p)
        self.assertEqual(r["channels"]["L"]["clicks"], 0)
        self.assertGreaterEqual(r["channels"]["R"]["clicks"], 190)
        self.assertEqual(len(r["asymmetric"]), 1)
        a = r["asymmetric"][0]
        self.assertEqual((a["channel"], a["from_s"], a["to_s"]), ("R", 2, 4))
        self.assertIn("ONE-EAR", audio.render(r))

    def test_same_clicks_on_both_channels_are_not_one_ear(self):
        n = FR * 4
        left, right = tone(n), tone(n)
        for k in range(100):
            left[FR + 40 * k + 7] += 9000
            right[FR + 40 * k + 7] += 9000
        write(self.p, left, right)
        r = audio.analyze(self.p)
        self.assertGreater(r["channels"]["L"]["clicks"], 90)
        self.assertGreater(r["channels"]["R"]["clicks"], 90)
        self.assertEqual(r["asymmetric"], [])

    def test_a_loud_but_smooth_waveform_is_not_a_click(self):
        write(self.p, tone(FR * 3, amp=30000, hz=100), tone(FR * 3, amp=30000, hz=100))
        self.assertEqual(audio.analyze(self.p)["channels"]["L"]["clicks"], 0)

    def test_mono_or_8bit_rejected(self):
        with wave.open(str(self.p), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(FR)
            w.writeframes(b"\0\0" * 100)
        with self.assertRaises(ValueError):
            audio.analyze(self.p)

    def test_known_real_capture_flags_right_channel(self):
        real = audio.ROOT / "logs" / "wav_lk.wav" if hasattr(audio, "ROOT") else Path("logs/wav_lk.wav")
        real = Path(__file__).resolve().parents[2] / "logs" / "wav_lk.wav"
        if not real.exists():
            self.skipTest("local capture logs/wav_lk.wav not present")
        r = audio.analyze(real)
        self.assertTrue(any(a["channel"] == "R" and a["from_s"] <= 90 <= a["to_s"] for a in r["asymmetric"]))
        self.assertFalse(any(a["channel"] == "L" for a in r["asymmetric"]))


if __name__ == "__main__":
    unittest.main()
