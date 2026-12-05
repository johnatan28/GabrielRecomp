import math
import random
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from vhlib import audio  # noqa: E402


def write_wav(path, secs, right_hiss):
    rnd = random.Random(1)
    fr = 8000
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(fr)
        frames = bytearray()
        for i in range(int(secs * fr)):
            tone = int(3000 * math.sin(2 * math.pi * 220 * i / fr))
            r = tone + (rnd.randint(-600, 600) if right_hiss else 0)
            frames += struct.pack("<hh", tone, max(-32768, min(32767, r)))
        w.writeframes(bytes(frames))


class HfBalance(unittest.TestCase):
    def test_hiss_in_one_channel_is_flagged_and_a_clean_mix_is_not(self):
        with tempfile.TemporaryDirectory() as d:
            bad, good = Path(d) / "bad.wav", Path(d) / "good.wav"
            write_wav(bad, 20, True)
            write_wav(good, 20, False)
            hb = audio.analyze(bad)["hf"]
            hg = audio.analyze(good)["hf"]
        self.assertEqual(hb["louder"], "R")
        self.assertGreater(hb["imbalance"], audio.HF_RATIO_MAX)
        self.assertLessEqual(hg["imbalance"], audio.HF_RATIO_MAX)


if __name__ == "__main__":
    unittest.main()
