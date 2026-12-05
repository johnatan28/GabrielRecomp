import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from vhlib import marks  # noqa: E402
from vhlib.common import HarnessError  # noqa: E402


class Marks(unittest.TestCase):
    def test_mark_moves_only_the_new_frames_into_numbered_folders(self):
        with tempfile.TemporaryDirectory() as t:
            dump = Path(t) / "s1" / "dump"
            dump.mkdir(parents=True)
            for i in range(3):
                (dump / f"f_{i:05d}_00A00000.bmp").write_bytes(b"x")
            with mock.patch.object(marks.time, "sleep"):
                target, n = marks.mark(1.0, "s1", Path(t))
                self.assertEqual((target.name, n), ("mark01", 3))
                (dump / "f_00000_00A00000.bmp").write_bytes(b"y")       # the game dumped one more during the second mark
                target2, n2 = marks.mark(1.0, "s1", Path(t))
            self.assertEqual((target2.name, n2), ("mark02", 1))
            self.assertEqual(len(list((dump / "mark01").glob("*.bmp"))), 3)
            self.assertFalse((dump / "f").exists(), "the flag file must be removed after a mark")

    def test_mark_needs_a_session_with_a_dump_folder(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / "s2").mkdir()
            with self.assertRaises(HarnessError):
                marks.mark(1.0, "s2", Path(t))

    def test_report_without_marks(self):
        with tempfile.TemporaryDirectory() as t:
            self.assertEqual(marks.report("none", Path(t)), "no marks recorded")


if __name__ == "__main__":
    unittest.main()
