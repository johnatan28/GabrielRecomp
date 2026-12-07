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

WM_COMMAND, CB_SETCURSEL, CB_GETCURSEL, BM_SETCHECK, BM_GETCHECK = 0x0111, 0x014E, 0x0147, 0x00F1, 0x00F0
IDOK, IDCANCEL, IDC_SCALE, IDC_ASPECT, IDC_VSYNC, IDC_FULL, IDC_DEFAULTS = 1, 2, 101, 102, 103, 104, 105
VIDEO_VARS = ("VH_SCALE", "VH_ASPECT", "VH_VSYNC", "RECOMP_FULLSCREEN", "RECOMPLAUNCHER_DATA",
              "RECOMPLAUNCHER_MODE", "RECOMPLAUNCHER")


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
            f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /I"{src}" '
            f'"{src / "stub/vh_stub.c"}" "{src / "stub/vh_settings.c"}" "{src / "stub/vh_options_window.c"}" '
            f'"{src / "vh_launch.c"}" "{out / "vh_stub.res"}" /Fo"{out}\\\\" /Fe"{out / "GabrielRecomp.exe"}" '
            f'/link /SUBSYSTEM:WINDOWS /MANIFEST:NO shell32.lib user32.lib gdi32.lib || exit /b 7\r\n'
            f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS "{ROOT / "harness/tests/fake_game.c"}" '
            f'/Fo"{out}\\\\" /Fe"{out / "fake_game.exe"}" || exit /b 6\r\n',
            encoding="ascii")
        b = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, encoding="oem", errors="replace",
                           timeout=300)
        if b.returncode:
            raise AssertionError("build failed:\n" + (b.stdout or "") + (b.stderr or ""))
        cls.stub = out / "GabrielRecomp.exe"
        cls.fake = out / "fake_game.exe"

    @classmethod
    def tearDownClass(cls):
        cls._tmp.cleanup()

    def setUp(self):
        self.data = Path(tempfile.mkdtemp(dir=self.tmp, prefix="data "))

    def build_game(self):
        (self.data / "build").mkdir(exist_ok=True)
        (self.data / "game").mkdir(exist_ok=True)
        (self.data / "build/GabrielRecomp-game.exe").write_bytes(self.fake.read_bytes())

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
    def start_window(self, *args, **env):
        p = subprocess.Popen([str(self.stub), *args], env=self.env(RECOMPLAUNCHER_DATA=str(self.data), **env),
                             startupinfo=hidden())
        w = find_window(p.pid)
        if not w:
            p.kill()
            self.fail("options window not found")
        self.assertFalse(user32.IsWindowVisible(w))  # the test never shows anything
        return p, w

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


if __name__ == "__main__":
    unittest.main()
