"""The D3D11 back end itself, on WARP and a small guest memory, without starting the game."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_launch_args import ROOT, find_vcvars

KERNEL = ROOT / "tools" / "xboxrecomp" / "src" / "kernel"


class BackendSurface(unittest.TestCase):
    def test_a_clip_is_a_window_onto_the_surface(self):
        vcvars = find_vcvars()
        if vcvars is None:
            self.skipTest("MSVC (vcvars64.bat) not found")
        if not KERNEL.is_dir():
            self.skipTest("tools/xboxrecomp not checked out")
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR") or None) as directory:
            tmp, exe, build = Path(directory), Path(directory) / "t.exe", Path(directory) / "build.bat"
            source = ROOT / "harness" / "tests" / "backend_surface_test.c"
            build.write_text(f'@echo off\ncall "{vcvars}" >nul || exit /b 9\n'
                             f'cl /nologo /std:c11 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I"{KERNEL}" /I"{ROOT / "src"}" /I"{ROOT / "src/gpu"}" '
                             f'"{source}" /Fe"{exe}" d3d11.lib dxgi.lib d3dcompiler.lib dxguid.lib user32.lib\n', encoding="ascii")
            r = subprocess.run(["cmd", "/c", str(build)], cwd=tmp, timeout=180, capture_output=True, text=True, errors="replace")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            for scale in ("1", "4"):
                with self.subTest(scale=scale):
                    r = subprocess.run([str(exe), scale], cwd=tmp, timeout=120, capture_output=True, text=True, errors="replace")
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-1500:])


if __name__ == "__main__":
    unittest.main()
