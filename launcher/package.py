"""Make the RecompLauncher release zip: GabrielRecomp-v<version>-windows-x64.zip.

    py -3 launcher/package.py --version 0.1.0 [--build build-llvmmingw]

The zip holds no game code and no game files: no generated C, no objects made from it, nothing
from the disc. The setup step (launcher/prepare.py) recompiles on the player's PC and checks
the result against runtime/gen_hashes.json -- hashes of the generated files this release was
tested with, which reveal nothing of the game.

Needs (not in git): a llvm-mingw build of this repo (`--build`), tools/llvm-mingw-*/,
tools/release-deps/python-*-embed-amd64.zip and capstone-*-win_amd64.whl, tools/xboxrecomp/.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shlex
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLKIT = ROOT / "tools" / "xboxrecomp"
DEPS = ROOT / "tools" / "release-deps"
GEN = ROOT / "src" / "recomp" / "gen"
GAME_OBJECTS = ("src/main.c", "src/vh_launch.c", "src/recomp_manual.c", "src/gpu/d3d11_backend.c")

# llvm-mingw pieces the x86_64 build needs. Everything else (other targets, lldb, clangd,
# python for lldb, sanitizers) stays out.
TOOLCHAIN_BIN = ("clang.exe", "clang-23.exe", "ld.lld.exe", "lld.exe", "x86_64-w64-mingw32-clang.exe",
                 "x86_64-w64-windows-gnu.cfg", "mingw32-common.cfg", "libLLVM-23.dll", "libclang-cpp.dll",
                 "libc++.dll", "libunwind.dll", "libwinpthread-1.dll")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def one(pattern: str, where: Path) -> Path:
    hits = sorted(where.glob(pattern))
    if len(hits) != 1:
        sys.exit("expected exactly one %s in %s, found %d" % (pattern, where, len(hits)))
    return hits[0]


def ninja_vars(build: Path, target_line: str) -> dict:
    """The variables of the ninja build statement that starts with target_line."""
    lines = (build / "build.ninja").read_text(encoding="utf-8").splitlines()
    for i, line in enumerate(lines):
        if line.startswith(target_line):
            out = {}
            for v in lines[i + 1:]:
                if not v.startswith("  "):
                    break
                k, _, val = v.strip().partition(" = ")
                out[k] = val
            return out
    sys.exit("not in build.ninja: %s" % target_line)


def build_json(build: Path, sdk_lib: Path) -> dict:
    gen_obj = "build CMakeFiles/GabrielRecomp.dir/src/recomp/gen/recomp_0000.c.obj:"
    cv = ninja_vars(build, gen_obj)
    cflags = shlex.split(cv["DEFINES"], posix=False) + shlex.split(cv["FLAGS"], posix=False) + ["-w"]
    lv = ninja_vars(build, "build GabrielRecomp.exe:")
    libs = []
    for tok in shlex.split(lv["LINK_LIBRARIES"], posix=False):
        if tok.endswith(".a"):
            src = build / tok
            shutil.copy2(src, sdk_lib / src.name)
            libs.append(src.name)
        else:
            libs.append(tok)
    alias = build / "mingw-libalias" / "libxaudio2.a"      # see CMakeLists.txt (MinGW block)
    shutil.copy2(alias, sdk_lib / alias.name)
    objects = []
    for s in GAME_OBJECTS:
        obj = build / "CMakeFiles" / "GabrielRecomp.dir" / (s + ".obj")
        name = Path(s).stem + ".o"
        shutil.copy2(obj, sdk_lib / name)
        objects.append(name)
    return {"cflags": cflags, "include_dirs": [], "ldflags": shlex.split(lv.get("LINK_FLAGS", ""), posix=False),
            "objects": objects, "libs": libs}


def stage(version: str, build: Path, out_dir: Path) -> Path:
    name = "GabrielRecomp-v%s-windows-x64" % version
    dst = out_dir / name
    if dst.exists():
        shutil.rmtree(dst)
    rt = dst / "runtime"
    (rt / "sdk" / "lib").mkdir(parents=True)

    shutil.copy2(build / "GabrielRecompStub.exe", dst / "GabrielRecomp.exe")
    shutil.copy2(ROOT / "recomplauncher.json", dst / "recomplauncher.json")
    shutil.copy2(ROOT / "LICENSE", dst / "LICENSE.txt") if (ROOT / "LICENSE").exists() else None
    for doc in ("README.txt", "ANTIVIRUS.txt"):          # what a player reads first
        shutil.copy2(ROOT / "launcher" / doc, dst / doc)

    (rt / "prepare").mkdir()
    shutil.copy2(ROOT / "launcher" / "prepare.py", rt / "prepare" / "prepare.py")

    # Toolkit (MIT): the pipeline's Python steps and the runtime templates it writes from.
    shutil.copytree(TOOLKIT / "tools", rt / "toolkit" / "tools",
                    ignore=shutil.ignore_patterns("output", "__pycache__", "test_*.py", "tests", "*.xbe"))
    shutil.copytree(TOOLKIT / "templates" / "runtime", rt / "toolkit" / "templates" / "runtime")
    lic = rt / "licenses"
    lic.mkdir()
    shutil.copy2(TOOLKIT / "LICENSE", lic / "xboxrecomp-LICENSE.txt")

    # Python (PSF) with capstone (BSD).
    py = rt / "python"
    with zipfile.ZipFile(one("python-*-embed-amd64.zip", DEPS)) as z:
        z.extractall(py)
    site = py / "Lib" / "site-packages"
    with zipfile.ZipFile(one("capstone-*-win_amd64.whl", DEPS)) as z:
        z.extractall(site)
    pth = one("python3*._pth", py)
    pth.write_text(pth.read_text(encoding="utf-8").rstrip() + "\nLib\\site-packages\n", encoding="utf-8")
    shutil.copy2(py / "LICENSE.txt", lic / "python-LICENSE.txt") if (py / "LICENSE.txt").exists() else None

    # Compiler (LLVM: Apache-2.0 with LLVM exception; mingw-w64 runtime: ZPL / public domain).
    lm = one("llvm-mingw-*-ucrt-x86_64", ROOT / "tools")
    tc = rt / "toolchain"
    (tc / "bin").mkdir(parents=True)
    for f in TOOLCHAIN_BIN:
        if (lm / "bin" / f).exists():
            shutil.copy2(lm / "bin" / f, tc / "bin" / f)
    shutil.copytree(lm / "include", tc / "include")
    shutil.copytree(lm / "x86_64-w64-mingw32", tc / "x86_64-w64-mingw32",
                    ignore=shutil.ignore_patterns("*.dll", "bin", "share"))
    clang_res = one("lib/clang/*", lm)
    shutil.copytree(clang_res / "include", tc / "lib" / "clang" / clang_res.name / "include")
    shutil.copytree(clang_res / "lib" / "windows", tc / "lib" / "clang" / clang_res.name / "lib" / "windows",
                    ignore=shutil.ignore_patterns("*asan*", "*ubsan*", "*fuzzer*", "*profile*", "*tsan*",
                                                  "*.dll", "*i386*", "*aarch64*", "*armv7*"))
    shutil.copy2(lm / "LICENSE.TXT", lic / "llvm-mingw-LICENSE.txt")

    # What the player's build links with, and what it must reproduce.
    cfg = build_json(build, rt / "sdk" / "lib")
    (rt / "sdk" / "build.json").write_text(json.dumps(cfg, indent=1), encoding="utf-8")
    hashes = {p.name: sha256(p) for p in sorted(GEN.iterdir()) if p.is_file()}
    (rt / "gen_hashes.json").write_text(json.dumps(hashes, indent=1), encoding="utf-8")
    commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"],
                            capture_output=True, text=True).stdout.strip()
    bid = hashlib.sha256(json.dumps([version, commit, cfg, hashes], sort_keys=True).encode()).hexdigest()[:16]
    (rt / "build_id.txt").write_text("%s-%s\n" % (version, bid), encoding="utf-8")

    # Never ship game-derived files.
    leaks = [p for p in dst.rglob("*") if p.suffix.lower() in (".xbe", ".iso", ".xiso")
             or re.match(r"recomp_\d{4}\.c$|recomp_dispatch\.c$|recomp_funcs\.h$", p.name)]
    if leaks:
        sys.exit("refusing to package game-derived files: %s" % leaks[:5])
    return dst


def make_zip(staged: Path) -> Path:
    z = staged.parent / (staged.name + ".zip")      # with_suffix would cut the name at "v0.1"
    if z.exists():
        z.unlink()
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for p in sorted(staged.rglob("*")):
            if p.is_file():
                zf.write(p, p.relative_to(staged).as_posix())   # recomplauncher.json at the top
    return z


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--build", default=str(ROOT / "build-llvmmingw"))
    ap.add_argument("--out", default=str(ROOT / "dist"))
    ap.add_argument("--no-zip", action="store_true")
    a = ap.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+", a.version):
        sys.exit("--version must be X.Y.Z")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    staged = stage(a.version, Path(a.build), out)
    print("staged", staged)
    if not a.no_zip:
        z = make_zip(staged)
        print("zip", z, z.stat().st_size, "bytes", "sha256", sha256(z))
    return 0


if __name__ == "__main__":
    sys.exit(main())
