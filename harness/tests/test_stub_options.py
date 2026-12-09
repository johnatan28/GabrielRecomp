"""The release program (src/stub) end to end, with a fake game in place of the built one.

Builds the stub and harness/tests/fake_game.c with MSVC in a temporary folder. The options
window is started hidden (SW_HIDE through STARTUPINFO) and driven with window messages, so no
window ever shows on the desktop. Nothing of the real game runs.
"""
import ctypes
import os
import subprocess
import tempfile
import time
import unittest
from ctypes import wintypes
from pathlib import Path

from test_launch_args import ROOT, find_vcvars
from test_launcher_resources import check_backdrop, check_fireplace, check_icon, resources

user32 = ctypes.WinDLL("user32", use_last_error=True)
EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.FindWindowExW.restype = wintypes.HWND
user32.FindWindowExW.argtypes = [wintypes.HWND, wintypes.HWND, wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.GetDlgItem.restype = wintypes.HWND
user32.GetDlgItem.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, ctypes.c_void_p]


def get_text(hwnd):
    buf = ctypes.create_unicode_buffer(1024)
    user32.SendMessageW(hwnd, WM_GETTEXT, 1024, ctypes.addressof(buf))
    return buf.value

WM_COMMAND, CB_SETCURSEL, CB_GETCURSEL, BM_SETCHECK, BM_GETCHECK = 0x0111, 0x014E, 0x0147, 0x00F1, 0x00F0
WM_ACTIVATE, WA_INACTIVE, WA_ACTIVE = 0x0006, 0, 1
WM_ENTERIDLE, MSGF_DIALOGBOX = 0x0121, 0
WM_TIMER, IDT_MODAL_AUDIO_FOCUS = 0x0113, 0x5648
WM_TEST_SET_FOREGROUND, WM_TEST_CREATE_MODAL = 0x8040, 0x8041
WM_TEST_START_MODAL_POLL, WM_TEST_STOP_MODAL_POLL = 0x8042, 0x8043
IDOK, IDCANCEL, IDC_SCALE, IDC_ASPECT, IDC_VSYNC, IDC_FULL, IDC_DEFAULTS = 1, 2, 101, 102, 103, 104, 105
IDC_STATUS, IDC_DISC, IDC_INSTALL, IDC_PROGRESS = 107, 108, 111, 112
IDC_LANGUAGE, IDC_AMBIENCE, IDC_EFFECTS, IDC_SAVE = 113, 114, 115, 116
WM_SETTEXT, WM_GETTEXT, PBM_GETPOS = 0x000C, 0x000D, 0x0408
VIDEO_VARS = ("VH_SCALE", "VH_ASPECT", "VH_VSYNC", "RECOMP_FULLSCREEN", "RECOMPLAUNCHER_DATA",
              "RECOMPLAUNCHER_MODE", "RECOMPLAUNCHER", "VH_GAME_LANGUAGE")


def hidden():
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 0  # SW_HIDE
    return si


def find_window(pid, timeout=15.0):
    found = []

    def cb(hwnd, _):
        p = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        buf = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, buf, 64)
        if p.value == pid and buf.value == "GabrielRecompOptions":
            found.append(hwnd)
        return True

    end = time.time() + timeout
    while time.time() < end:
        found.clear()
        user32.EnumWindows(EnumWindowsProc(cb), 0)
        if found:
            # A sent message is handled only once the window's thread pumps messages, i.e.
            # after WM_CREATE has built and set up every control: no half-made window.
            user32.SendMessageW(found[0], 0, 0, 0)  # WM_NULL
            return found[0]
        time.sleep(0.1)
    return None


class StubOptions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        vcvars = find_vcvars()
        if vcvars is None:
            raise unittest.SkipTest("MSVC (vcvars64.bat) not found")
        cls._tmp = tempfile.TemporaryDirectory()
        cls.tmp = Path(cls._tmp.name)
        out = cls.tmp / "bin"
        out.mkdir()
        src = ROOT / "src"
        bat = cls.tmp / "build.bat"
        bat.write_text(
            "@echo off\r\n"
            f'call "{vcvars}" >nul || exit /b 9\r\n'
            f'cd /d "{src / "stub"}"\r\n'
            f'rc /nologo /fo "{out / "vh_stub.res"}" vh_stub.rc || exit /b 8\r\n'
            f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /DVH_OPTIONS_TEST /I"{src}" /I"{src / "stub"}" '
            f'"{src / "stub/vh_stub.c"}" "{src / "stub/vh_settings.c"}" "{src / "stub/vh_options_window.c"}" '
            f'"{ROOT / "harness/tests/fake_menu_audio.c"}" '
            f'"{src / "stub/vh_proc.c"}" '
            f'"{src / "vh_launch.c"}" "{out / "vh_stub.res"}" /Fo"{out}\\\\" /Fe"{out / "GabrielRecomp.exe"}" '
            f'/link /SUBSYSTEM:WINDOWS /MANIFEST:NO shell32.lib user32.lib gdi32.lib comctl32.lib comdlg32.lib winmm.lib '
            f'ole32.lib uxtheme.lib || exit /b 7\r\n'
            f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS "{ROOT / "harness/tests/fake_game.c"}" '
            f'/Fo"{out}\\\\" /Fe"{out / "fake_game.exe"}" '
            # a window program like the real game: a console one would open a terminal window
            f'/link /SUBSYSTEM:WINDOWS /ENTRY:wmainCRTStartup || exit /b 6\r\n'
            f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS "{ROOT / "harness/tests/fake_prepare.c"}" '
            f'/Fo"{out}\\\\" /Fe"{out / "fake_prepare.exe"}" || exit /b 5\r\n',
            encoding="ascii")
        b = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, encoding="oem", errors="replace",
                           timeout=300)
        if b.returncode:
            raise AssertionError("build failed:\n" + (b.stdout or "") + (b.stderr or ""))
        cls.stub = out / "GabrielRecomp.exe"
        cls.fake = out / "fake_game.exe"
        # A release folder whose setup step is fake_prepare.exe.
        cls.rel = cls.tmp / "release"
        (cls.rel / "runtime/python").mkdir(parents=True)
        (cls.rel / "GabrielRecomp.exe").write_bytes(cls.stub.read_bytes())
        (cls.rel / "runtime/python/python.exe").write_bytes((out / "fake_prepare.exe").read_bytes())
        (cls.rel / "runtime/python/fake_game.exe").write_bytes(cls.fake.read_bytes())

    @classmethod
    def tearDownClass(cls):
        cls._tmp.cleanup()

    def setUp(self):
        self.data = Path(tempfile.mkdtemp(dir=self.tmp, prefix="data "))
        self.audio_log = self.data / "menu-audio.log"

    def audio_states(self):
        if not self.audio_log.exists():
            return []
        return [tuple(int(value) for value in line.split())
                for line in self.audio_log.read_text(encoding="ascii").splitlines()]

    def test_launcher_embeds_icon(self):
        with resources(self.stub) as read:
            check_icon(self, read)

    def test_launcher_embeds_bounded_fireplace_loop(self):
        with resources(self.stub) as read:
            check_fireplace(self, read)

    def test_launcher_embeds_high_resolution_backdrop(self):
        with resources(self.stub) as read:
            check_backdrop(self, read)

    def build_game(self):
        (self.data / "build").mkdir(exist_ok=True)
        (self.data / "game").mkdir(exist_ok=True)
        (self.data / "build/GabrielRecomp-game.exe").write_bytes(self.fake.read_bytes())
        (self.data / "build/prepared.json").write_text("{}", encoding="ascii")

    def env(self, **extra):
        e = {k: v for k, v in os.environ.items() if k.upper() not in VIDEO_VARS}
        e.update(extra)
        return e

    def run_txt(self):
        p = self.data / "build/run.txt"
        if not p.exists():
            return None
        return dict(line.split("=", 1) for line in p.read_text(encoding="utf-8-sig").splitlines())

    def game_run(self) -> dict:
        run = self.run_txt()
        self.assertIsNotNone(run, "the game was not started")
        assert run is not None
        return run

    def launcher_args(self):
        return [str(self.stub), f"--game={self.data / 'game'}", "--data", str(self.data)]

    # --- RecompLauncher's Play: no window, settings.ini applied -----------------------------
    def test_interrupted_rebuild_cannot_start_a_leftover_exe(self):
        self.build_game()
        (self.data / "build/prepared.json").unlink()
        r = subprocess.run(self.launcher_args(), env=self.env(RECOMPLAUNCHER="1"), timeout=60,
                           startupinfo=hidden(), capture_output=True, text=True)
        self.assertEqual(r.returncode, 3)
        self.assertIn("has not been built", r.stdout)
        self.assertIsNone(self.run_txt())

    def test_stale_standalone_build_offers_update_from_retained_copy(self):
        self.build_game()
        (self.data / "game/default.xbe").touch()
        release = self.data / "preview"
        (release / "runtime").mkdir(parents=True)
        stub = release / "GabrielRecomp.exe"
        stub.write_bytes(self.stub.read_bytes())
        (release / "runtime/build_id.txt").write_text("0.1.2-current\n", encoding="ascii")
        marker = self.data / "build/prepared.json"
        for current, build_id in ((False, "0.1.1-old"), (True, "0.1.2-current")):
            marker.write_text(f'{{\n "build_id": "{build_id}"\n}}', encoding="ascii")
            p = subprocess.Popen([str(stub)], env=self.env(RECOMPLAUNCHER_DATA=str(self.data)), startupinfo=hidden())
            self.addCleanup(self.end, p)
            w = find_window(p.pid)
            self.assertTrue(w)
            self.assertEqual(bool(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK))), current)
            self.assertEqual(bool(user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL))), not current)
            if not current:
                self.assertEqual(get_text(user32.GetDlgItem(w, IDC_DISC)), str(self.data / "game"))
                self.assertIn("Update", get_text(user32.GetDlgItem(w, IDC_STATUS)))
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(30), 0)

    def test_play_from_launcher_applies_settings_without_window(self):
        self.build_game()
        (self.data / "settings.ini").write_text("[video]\nscale = 2\naspect = blur\n", encoding="ascii")
        r = subprocess.run(self.launcher_args(), env=self.env(RECOMPLAUNCHER="1"), timeout=60,
                           startupinfo=hidden())
        self.assertEqual(r.returncode, 7)  # the fake game's exit code comes back
        run = self.game_run()
        self.assertEqual((run["VH_SCALE"], run["VH_ASPECT"], run["VH_VSYNC"], run["RECOMP_FULLSCREEN"]),
                         ("2", "blur", "", ""))
        self.assertIn(f'"--game={self.data / "game"}" "--data" "{self.data}"', run["cmd"])

    def test_no_settings_file_is_the_original_run(self):
        self.build_game()
        r = subprocess.run(self.launcher_args(), env=self.env(), timeout=60, startupinfo=hidden())
        self.assertEqual(r.returncode, 7)
        run = self.game_run()
        self.assertEqual([run[k] for k in ("VH_SCALE", "VH_ASPECT", "VH_VSYNC", "RECOMP_FULLSCREEN")],
                         ["", "", "", ""])
        self.assertFalse((self.data / "settings.ini").exists())  # Play never writes it
        self.assertEqual(run["VH_GAME_LANGUAGE"], "")

    def test_play_from_launcher_applies_spanish(self):
        self.build_game()
        (self.data / "settings.ini").write_text("[game]\nlanguage=es\n", encoding="ascii")
        r = subprocess.run(self.launcher_args(), env=self.env(), timeout=60, startupinfo=hidden())
        self.assertEqual(r.returncode, 7)
        self.assertEqual(self.game_run()["VH_GAME_LANGUAGE"], "es")

    def test_unsupported_language_does_not_override_original(self):
        self.build_game()
        (self.data / "settings.ini").write_text("[game]\nlanguage=es-extra\n", encoding="ascii")
        r = subprocess.run(self.launcher_args(), env=self.env(), timeout=60, startupinfo=hidden())
        self.assertEqual(r.returncode, 7)
        self.assertEqual(self.game_run()["VH_GAME_LANGUAGE"], "")

    def test_player_launch_options_win_over_the_file(self):
        self.build_game()
        (self.data / "settings.ini").write_text("[video]\nscale = 2\n", encoding="ascii")
        subprocess.run(self.launcher_args(), env=self.env(VH_SCALE="3"), timeout=60, startupinfo=hidden())
        self.assertEqual(self.game_run()["VH_SCALE"], "3")

    def test_big_picture_starts_full_screen(self):
        self.build_game()
        subprocess.run(self.launcher_args(), env=self.env(RECOMPLAUNCHER="1", RECOMPLAUNCHER_MODE="bigpicture"),
                       timeout=60, startupinfo=hidden())
        self.assertEqual(self.game_run()["RECOMP_FULLSCREEN"], "1")

    def test_not_built_from_launcher(self):
        r = subprocess.run(self.launcher_args(), env=self.env(), capture_output=True, timeout=60,
                           startupinfo=hidden())
        self.assertEqual(r.returncode, 3)
        self.assertIn(b"not been built", r.stdout)

    # --- Started on its own: the options window ---------------------------------------------
    @staticmethod
    def end(p):
        """A failed test must not leave a hidden window behind (e.g. one asking "Stop and quit?")."""
        if p.poll() is None:
            p.kill()
            p.wait(30)

    def start_window(self, *args, **env):
        p = subprocess.Popen([str(self.stub), *args],
                             env=self.env(RECOMPLAUNCHER_DATA=str(self.data),
                                          VH_MENU_AUDIO_TEST_LOG=str(self.audio_log), **env),
                             startupinfo=hidden())
        self.addCleanup(self.end, p)
        w = find_window(p.pid)
        if not w:
            p.kill()
            self.fail("options window not found")
        self.assertFalse(user32.IsWindowVisible(w))  # the test never shows anything
        return p, w

    def test_modal_audio_tracks_foreground_changes_while_owner_stays_disabled(self):
        (self.data / "settings.ini").write_text("[launcher]\nambience=1\neffects=0\n", encoding="ascii")
        p, w = self.start_window()
        try:
            dialog = user32.SendMessageW(w, WM_TEST_CREATE_MODAL, 0, 0)
            self.assertTrue(dialog, "could not create the owned modal-window fixture")
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, dialog)
            user32.SendMessageW(w, WM_ACTIVATE, WA_ACTIVE, 0)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))

            # A native file/folder picker disables its owner; the owned dialog remains foreground.
            user32.EnableWindow(w, False)
            user32.SendMessageW(w, WM_ACTIVATE, WA_INACTIVE, 0)
            user32.SendMessageW(w, WM_ENTERIDLE, MSGF_DIALOGBOX, dialog)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))

            # Alt-tabbing leaves the owner disabled but moves the foreground elsewhere.
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, 0)
            user32.SendMessageW(w, WM_ENTERIDLE, MSGF_DIALOGBOX, dialog)
            self.assertEqual(self.audio_states()[-1], (1, 0, 0))

            # Returning to the still-open owned dialog resumes ambience.
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, dialog)
            user32.SendMessageW(w, WM_ENTERIDLE, MSGF_DIALOGBOX, dialog)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))

            # After the dialog closes, ordinary app deactivation still pauses audio.
            user32.EnableWindow(w, True)
            user32.SendMessageW(w, WM_ACTIVATE, WA_ACTIVE, 0)
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, 0)
            user32.SendMessageW(w, WM_ACTIVATE, WA_INACTIVE, 0)
            self.assertEqual(self.audio_states()[-1], (1, 0, 0))
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_modal_audio_timer_updates_focus_without_enteridle(self):
        (self.data / "settings.ini").write_text("[launcher]\nambience=1\neffects=0\n", encoding="ascii")
        p, w = self.start_window()
        try:
            dialog = user32.SendMessageW(w, WM_TEST_CREATE_MODAL, 0, 0)
            self.assertTrue(dialog, "could not create the owned modal-window fixture")
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, dialog)
            user32.SendMessageW(w, WM_ACTIVATE, WA_ACTIVE, 0)
            user32.EnableWindow(w, False)
            user32.SendMessageW(w, WM_ACTIVATE, WA_INACTIVE, 0)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))

            # Exercise the real timer and message queue, not a synthetic WM_TIMER.
            before_poll = len(self.audio_states())
            user32.SendMessageW(w, WM_TEST_START_MODAL_POLL, 0, 0)
            self.assertTrue(self.wait_for(
                lambda: len(self.audio_states()) > before_poll and self.audio_states()[-1] == (1, 0, 1),
                timeout=2), "modal focus timer did not fire")

            # Some modal dialogs suppress WM_ENTERIDLE; polling must still track alt-tab.
            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, 0)
            self.assertTrue(self.wait_for(lambda: self.audio_states()[-1] == (1, 0, 0), timeout=2),
                            "audio did not pause after the foreground left the owned dialog")

            user32.SendMessageW(w, WM_TEST_SET_FOREGROUND, 0, dialog)
            self.assertTrue(self.wait_for(lambda: self.audio_states()[-1] == (1, 0, 1), timeout=2),
                            "audio did not resume when the owned dialog returned to foreground")
            user32.SendMessageW(w, WM_TEST_STOP_MODAL_POLL, 0, 0)
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_window_play_saves_and_starts_the_game(self):
        self.build_game()
        p, w = self.start_window()
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_SCALE), CB_GETCURSEL, 0, 0), 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_ASPECT), CB_GETCURSEL, 0, 0), 0)
        self.assertTrue(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))
        user32.SendMessageW(user32.GetDlgItem(w, IDC_SCALE), CB_SETCURSEL, 2, 0)
        user32.SendMessageW(user32.GetDlgItem(w, IDC_ASPECT), CB_SETCURSEL, 2, 0)
        user32.SendMessageW(user32.GetDlgItem(w, IDC_VSYNC), BM_SETCHECK, 1, 0)
        user32.PostMessageW(w, WM_COMMAND, IDOK, 0)
        self.assertEqual(p.wait(60), 7)
        ini = (self.data / "settings.ini").read_text(encoding="ascii")
        for line in ("scale = 3", "aspect = zoom", "vsync = 1", "fullscreen = 0"):
            self.assertIn(line, ini)
        run = self.game_run()
        self.assertEqual((run["VH_SCALE"], run["VH_ASPECT"], run["VH_VSYNC"]), ("3", "zoom", "1"))
        self.assertIn(f'"--game={self.data / "game"}" "--data" "{self.data}"', run["cmd"])

    def test_pressing_enter_on_save_does_not_start_the_game(self):
        self.build_game()
        p, w = self.start_window()
        button = user32.GetDlgItem(w, IDC_SAVE)
        user32.PostMessageW(button, 0x0100, 0x0D, 1)  # WM_KEYDOWN, VK_RETURN
        deadline = time.monotonic() + 5
        while not (self.data / "settings.ini").exists() and p.poll() is None and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertEqual(get_text(user32.GetDlgItem(w, IDC_STATUS)), "Options saved.")
        self.assertIsNone(p.poll())
        self.assertIsNone(self.run_txt())
        user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
        self.assertEqual(p.wait(60), 0)

    def test_play_can_use_unsaved_options_for_this_launch(self):
        self.build_game()
        (self.data / "settings.ini.tmp").mkdir()
        p, w = self.start_window()
        user32.SendMessageW(user32.GetDlgItem(w, IDC_LANGUAGE), CB_SETCURSEL, 1, 0)
        user32.SendMessageW(w, WM_COMMAND, IDOK, 0)
        self.assertEqual(p.wait(5), 7)
        self.assertEqual(self.game_run()["VH_GAME_LANGUAGE"], "es")
        self.assertFalse((self.data / "settings.ini").exists())

    def test_save_options_without_installing_or_starting_the_game(self):
        p, w = self.start_window()
        lang = user32.GetDlgItem(w, IDC_LANGUAGE)
        self.assertTrue(lang, "missing game language selector")
        self.assertEqual(user32.SendMessageW(lang, CB_GETCURSEL, 0, 0), 0)
        user32.SendMessageW(lang, CB_SETCURSEL, 1, 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_AMBIENCE), BM_GETCHECK, 0, 0), 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_EFFECTS), BM_GETCHECK, 0, 0), 0)
        user32.SendMessageW(user32.GetDlgItem(w, IDC_AMBIENCE), BM_SETCHECK, 1, 0)
        user32.SendMessageW(w, WM_COMMAND, IDC_SAVE, 0)
        ini = (self.data / "settings.ini").read_text(encoding="ascii")
        for line in ("language = es", "ambience = 1", "effects = 0"):
            self.assertIn(line, ini)
        self.assertIsNone(p.poll())
        self.assertIsNone(self.run_txt())
        user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
        self.assertEqual(p.wait(60), 0)
        p, w = self.start_window()
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_LANGUAGE), CB_GETCURSEL, 0, 0), 1)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_AMBIENCE), BM_GETCHECK, 0, 0), 1)
        user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
        self.assertEqual(p.wait(60), 0)

    def test_window_shows_saved_settings_and_defaults_button(self):
        self.build_game()
        (self.data / "settings.ini").write_text("[video]\nscale = 4\naspect = stretch\nfullscreen = 1\n",
                                                encoding="ascii")
        p, w = self.start_window("--options", f"--game={self.data / 'game'}", "--data", str(self.data))
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_SCALE), CB_GETCURSEL, 0, 0), 3)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_ASPECT), CB_GETCURSEL, 0, 0), 3)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_FULL), BM_GETCHECK, 0, 0), 1)
        user32.SendMessageW(w, WM_COMMAND, IDC_DEFAULTS, 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_SCALE), CB_GETCURSEL, 0, 0), 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_ASPECT), CB_GETCURSEL, 0, 0), 0)
        self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_FULL), BM_GETCHECK, 0, 0), 0)
        user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
        self.assertEqual(p.wait(60), 0)
        self.assertIsNone(self.run_txt())  # Quit starts nothing
        self.assertIn("scale = 4", (self.data / "settings.ini").read_text(encoding="ascii"))  # nor saves

    def test_window_without_a_build_cannot_play(self):
        p, w = self.start_window()
        self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))
        user32.SendMessageW(w, WM_COMMAND, IDOK, 0)
        time.sleep(0.5)
        self.assertIsNone(p.poll())  # still open
        user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
        self.assertEqual(p.wait(60), 0)
        self.assertIsNone(self.run_txt())

    def test_data_folder_defaults_to_recompdata_next_to_the_exe(self):
        p = subprocess.Popen([str(self.stub)], env=self.env(), startupinfo=hidden())
        w = find_window(p.pid)
        try:
            self.assertIsNotNone(w)
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))  # no build there
        finally:
            if w:
                user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)
        self.assertFalse((self.stub.parent / "recompdata").exists())  # looking writes nothing

    # --- Not built yet: the window installs from the player's disc --------------------------
    def start_release_window(self):
        p = subprocess.Popen([str(self.rel / "GabrielRecomp.exe")],
                             env=self.env(RECOMPLAUNCHER_DATA=str(self.data),
                                          VH_MENU_AUDIO_TEST_LOG=str(self.audio_log)),
                             startupinfo=hidden())
        self.addCleanup(self.end, p)
        w = find_window(p.pid)
        if not w:
            p.kill()
            self.fail("options window not found")
        self.assertFalse(user32.IsWindowVisible(w))
        return p, w

    def install(self, w, disc):
        if disc:
            disc = Path(disc)
            disc.parent.mkdir(parents=True, exist_ok=True)
            disc.write_bytes(b"")
        user32.SendMessageW(user32.GetDlgItem(w, IDC_DISC), WM_SETTEXT, 0, ctypes.c_wchar_p(str(disc)))
        user32.PostMessageW(w, WM_COMMAND, IDC_INSTALL, 0)

    def wait_for(self, cond, timeout=30.0):
        end = time.time() + timeout
        while time.time() < end:
            if cond():
                return True
            time.sleep(0.1)
        return False

    def test_install_progress_keeps_fireplace_ambience_playing(self):
        (self.data / "settings.ini").write_text("[launcher]\nambience=1\neffects=0\n", encoding="ascii")
        p, w = self.start_release_window()
        try:
            user32.SendMessageW(w, WM_ACTIVATE, WA_ACTIVE, 0)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))
            audio_index = len(self.audio_states())
            disc = self.tmp / "audio-test.iso"
            self.install(w, disc)
            self.assertTrue(self.wait_for(
                lambda: "Recompiling" in get_text(user32.GetDlgItem(w, IDC_STATUS))),
                "the fake installer did not reach its progress state")
            during_install = self.audio_states()[audio_index:]
            self.assertTrue(during_install, "the install path did not report audio state")
            self.assertTrue(all(state == (1, 0, 1) for state in during_install), during_install)
            self.assertEqual(self.audio_states()[-1], (1, 0, 1))
            self.assertTrue(self.wait_for(lambda: user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK))))
        finally:
            if p.poll() is None:
                self.assertTrue(self.wait_for(lambda: user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK))))
                user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
                self.assertEqual(p.wait(60), 0)

    def test_window_installs_from_the_disc_then_plays(self):
        p, w = self.start_release_window()
        try:
            self.assertTrue(user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL)))
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))
            disc = self.tmp / "my discs" / "Van Helsing.iso"
            self.install(w, disc)
            self.assertTrue(self.wait_for(lambda: user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK))),
                            "Play never became available; status: " + get_text(user32.GetDlgItem(w, IDC_STATUS)))
            self.assertEqual(user32.SendMessageW(user32.GetDlgItem(w, IDC_PROGRESS), PBM_GETPOS, 0, 0), 1000)
            self.assertIn("Ready", get_text(user32.GetDlgItem(w, IDC_STATUS)))
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL)))
            args = (self.data / "prepare_args.txt").read_text(encoding="utf-8-sig")
            self.assertIn(f'"--game={disc}" "--data" "{self.data}" "--runtime" "{self.rel / "runtime"}"', args)
            self.assertIn(f'"{self.rel / "runtime/prepare/prepare.py"}"', args)
            user32.PostMessageW(w, WM_COMMAND, IDOK, 0)
            self.assertEqual(p.wait(60), 7)
        finally:
            if p.poll() is None:
                p.kill()
        self.assertIn(f'"--game={self.data / "game"}" "--data" "{self.data}"', self.game_run()["cmd"])

    def test_window_explains_a_wrong_disc_and_lets_the_player_try_again(self):
        p, w = self.start_release_window()
        try:
            self.install(w, self.tmp / "wrong game.iso")
            status = user32.GetDlgItem(w, IDC_STATUS)
            self.assertTrue(self.wait_for(lambda: "VU-041" in get_text(status)), get_text(status))
            self.assertTrue(self.wait_for(lambda: user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL))))
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))
            self.install(w, self.tmp / "Van Helsing.iso")
            self.assertTrue(self.wait_for(lambda: user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK))))
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_window_reports_a_failed_build(self):
        p, w = self.start_release_window()
        try:
            self.install(w, self.tmp / "fail.iso")
            status = user32.GetDlgItem(w, IDC_STATUS)
            self.assertTrue(self.wait_for(lambda: "prepare.log" in get_text(status)), get_text(status))
            self.assertTrue(user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL)))
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDOK)))
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_window_install_needs_a_full_path(self):
        p, w = self.start_release_window()
        try:
            self.install(w, "")
            time.sleep(0.5)
            self.assertFalse((self.data / "prepare_args.txt").exists())
            self.assertIn("disc", get_text(user32.GetDlgItem(w, IDC_STATUS)).lower())
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_window_install_refuses_a_missing_disc(self):
        p, w = self.start_release_window()
        try:
            user32.SendMessageW(user32.GetDlgItem(w, IDC_DISC), WM_SETTEXT, 0,
                                ctypes.c_wchar_p(str(self.tmp / "nowhere.iso")))
            user32.SendMessageW(w, WM_COMMAND, IDC_INSTALL, 0)
            self.assertIn("doesn't exist", get_text(user32.GetDlgItem(w, IDC_STATUS)))
            self.assertFalse((self.data / "prepare_args.txt").exists())
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_built_game_turns_install_off(self):
        self.build_game()
        p, w = self.start_window()
        try:
            self.assertFalse(user32.IsWindowEnabled(user32.GetDlgItem(w, IDC_INSTALL)))
        finally:
            user32.PostMessageW(w, WM_COMMAND, IDCANCEL, 0)
            self.assertEqual(p.wait(60), 0)

    def test_setup_step_without_a_disc_builds_from_the_kept_copy(self):
        # keeps_copy: RecompLauncher leaves --game out once the player's copy is gone.
        # The step must then run from <data>\game, not stop with "--data needs --game".
        r = subprocess.run([str(self.rel / "GabrielRecomp.exe"), "--prepare", "--data", str(self.data)],
                           capture_output=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        args = (self.data / "prepare_args.txt").read_text(encoding="utf-8-sig")
        self.assertIn(f'"--game={self.data / "game"}" "--data" "{self.data}"', args)


if __name__ == "__main__":
    unittest.main()
