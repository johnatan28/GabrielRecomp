"""Builds harness/tests/launch_args_test.c against src/vh_launch.c with MSVC and runs it.

Never starts the game: the test binary only parses arguments and lays out a data
folder inside a temporary fixture directory.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VSWHERE = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"


def find_vcvars():
    if not VSWHERE.exists():
        return None
    out = subprocess.run([str(VSWHERE), "-latest", "-products", "*", "-property", "installationPath"],
                         capture_output=True, text=True, timeout=60).stdout.strip()
    p = Path(out) / "VC/Auxiliary/Build/vcvars64.bat" if out else None
    return p if p and p.exists() else None


class LaunchArgs(unittest.TestCase):
    def test_launcher_args_and_data_dir(self):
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
                f'"{ROOT / "harness/tests/launch_args_test.c"}" "{ROOT / "src/vh_launch.c"}" '
                f'/Fo"{tmp}\\\\" /Fe"{tmp / "t.exe"}" /link shell32.lib\r\n',
                encoding="ascii")
            b = subprocess.run(["cmd", "/c", str(bat)], capture_output=True, encoding="oem", errors="replace",
                               timeout=300)
            self.assertEqual(b.returncode, 0, "build failed:\n" + (b.stdout or "") + (b.stderr or ""))
            r = subprocess.run([str(tmp / "t.exe"), str(fixture)], capture_output=True, encoding="oem", errors="replace",
                               timeout=60, cwd=str(tmp))
            self.assertEqual(r.returncode, 0, (r.stdout or "") + (r.stderr or ""))
            self.assertIn("OK", r.stdout)
            shutil.rmtree(fixture, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
