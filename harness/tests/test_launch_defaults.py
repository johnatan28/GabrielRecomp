"""The exe's own launch defaults that keep the console's one-CPU rules. A player starts it with no switch at all."""
import re
import unittest
from pathlib import Path

MAIN_C = Path(__file__).resolve().parents[2] / "src" / "main.c"


class LaunchDefaults(unittest.TestCase):
    def test_correctness_defaults_apply_to_every_start(self):
        src = MAIN_C.read_text(encoding="utf-8")
        always = src[:src.index('plain = getenv("RECOMP_PB_EXEC") == NULL')]     # what follows is skipped by a developer's own switches
        got = dict(re.findall(r'^\s*vh_setenv_default\("(\w+)",\s*"([^"]*)"\);', always, re.M))
        for name, value in {
            "RECOMP_CONTIG_AVOID_IMAGE": "1",    # VH-007
            "RECOMP_GUEST_LOCK": "1",            # VH-007
            "RECOMP_DISPATCH_GATE": "1",         # VH-016: a DPC beside the game's thread lost an update and hung the game
            "RECOMP_VBLANK_PRIO": "15",          # VH-008
            "RECOMP_APU_PRIO": "15",             # VH-008: a busy PC woke the sound thread late, a click each time
            "RECOMP_STRIP_ALT_WINDING": "1",     # VH-010
        }.items():
            self.assertEqual(got.get(name), value, name)

    def test_a_player_sees_no_developer_counters(self):
        """The window title is the game's name; the frame rate and draw count in it are a developer's switch."""
        for source in ("src/main.c", "src/stub/vh_settings.c", "src/stub/vh_launch.c"):
            path = MAIN_C.parents[1] / source
            if path.is_file():
                self.assertNotIn("RECOMP_WINDOW_STATS", path.read_text(encoding="utf-8"), source)


if __name__ == "__main__":
    unittest.main()
