"""Builds harness/tests/settings_test.c against src/stub/vh_settings.c with MSVC and runs it.

Never starts the game: the test binary only reads and writes a settings file in a temporary
folder and sets environment variables of its own process.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_launch_args import ROOT, find_vcvars


class Settings(unittest.TestCase):
    def test_settings_file_and_environment(self):
        vcvars = find_vcvars()
        if vcvars is None:
            self.skipTest("MSVC (vcvars64.bat) not found")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            fixture = tmp / "fixture"
            fixture.mkdir()
            bat = tmp / "build.bat"
            bat.write_text(
                "@echo off\r\n"
                f'call "{vcvars}" >nul || exit /b 9\r\n'
                f'cl /nologo /W4 /WX /D_CRT_SECURE_NO_WARNINGS /I"{ROOT / "src"}" '
                f'"{ROOT / "harness/tests/settings_test.c"}" "{ROOT / "src/stub/vh_settings.c"}" '
                f'/Fo"{tmp}\\\\" /Fe"{tmp / "t.exe"}"\r\n',
                encoding="ascii")
            b = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, encoding="oem", errors="replace",
                               timeout=300)
            self.assertEqual(b.returncode, 0, "build failed:\n" + (b.stdout or "") + (b.stderr or ""))
            r = subprocess.run([str(tmp / "t.exe"), str(fixture)], capture_output=True, encoding="oem",
                               errors="replace", timeout=60, cwd=str(tmp))
            self.assertEqual(r.returncode, 0, (r.stdout or "") + (r.stderr or ""))
            self.assertIn("OK", r.stdout)


if __name__ == "__main__":
    unittest.main()
