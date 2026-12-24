"""Exercise graphics policies in native unit binaries, without starting the game."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_launch_args import ROOT, find_vcvars


class GraphicsPolicies(unittest.TestCase):
    def test_native_policies(self):
        vcvars = find_vcvars()
        if vcvars is None:
            self.skipTest("MSVC (vcvars64.bat) not found")
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR") or None) as directory:
            tmp = Path(directory)
            for name in ("readback_policy_test", "device_policy_test", "raster_policy_test", "widescreen_test"):
                with self.subTest(name=name):
                    source = ROOT / "harness" / "tests" / (name + ".c")
                    exe = tmp / (name + ".exe")
                    build = tmp / "build.bat"
                    build.write_text(
                        f'@echo off\ncall "{vcvars}" >nul || exit /b 9\n'
                        f'cl /nologo /W4 /WX /std:c11 /D_CRT_SECURE_NO_WARNINGS '
                        f'/I"{ROOT / "src"}" /I"{ROOT / "src/gpu"}" '
                        f'"{source}" /Fe"{exe}"\n', encoding="ascii",
                    )
                    for command in (["cmd", "/c", str(build)], [str(exe)]):
                        result = subprocess.run(command, cwd=tmp, timeout=90,
                                                capture_output=True, text=True, errors="replace")
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
