"""The toolkit's GPU thread, in native unit binaries, without starting the game: a kickoff is answered at the
next command, a back end is told where the clip and a clear are, and the software depth buffer is left alone while it draws."""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_launch_args import ROOT, find_vcvars

KERNEL = ROOT / "tools" / "xboxrecomp" / "src" / "kernel"
EXECUTOR = ("nv2a_pb_exec.c", "nv2a_vsh_interp.c", "nv2a_combiner.c", "nv2a_flip_hold.c")


class GpuThread(unittest.TestCase):
    def run_native(self, name, sources, flags=""):
        vcvars = find_vcvars()
        if vcvars is None:
            self.skipTest("MSVC (vcvars64.bat) not found")
        if not KERNEL.is_dir():
            self.skipTest("tools/xboxrecomp not checked out")
        with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR") or None) as directory:
            tmp, exe, build = Path(directory), Path(directory) / (name + ".exe"), Path(directory) / "build.bat"
            files = " ".join(f'"{p}"' for p in (ROOT / "harness" / "tests" / (name + ".c"), *(KERNEL / s for s in sources)))
            build.write_text(f'@echo off\ncall "{vcvars}" >nul || exit /b 9\n'
                             f'cl /nologo /std:c11 /D_CRT_SECURE_NO_WARNINGS {flags} /I"{KERNEL}" /I"{KERNEL.parent}" {files} /Fe"{exe}"\n',
                             encoding="ascii")
            for command in (["cmd", "/c", str(build)], [str(exe)]):
                r = subprocess.run(command, cwd=tmp, timeout=180, capture_output=True, text=True, errors="replace")
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_a_kickoff_is_answered_at_the_next_command(self):
        self.run_native("pb_kickoff_test", ("nv2a_pb_scan.c",))

    def test_a_back_end_is_told_where_the_clip_and_the_clear_are(self):
        self.run_native("pb_clip_test", EXECUTOR)

    def test_a_back_end_needs_no_software_depth_buffer(self):
        self.run_native("pb_zclear_test", EXECUTOR, "/Dmalloc=test_malloc")


if __name__ == "__main__":
    unittest.main()
