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


def generated_object_line(build: Path) -> str:
    # Ninja may escape or rewrite source paths in its emitted object names.
    with (build / "build.ninja").open(encoding="utf-8") as f:
        candidates = [line.split(".obj:", 1)[0] + ".obj:" for line in f
                      if line.startswith("build CMakeFiles/GabrielRecomp.dir/") and "/recomp_0000.c.obj:" in line]
    if len(candidates) != 1:
        sys.exit("could not identify the reference generated object in build.ninja")
    return candidates[0]


def read_profile_hashes(edition: str) -> dict[str, str]:
    path = ROOT / "launcher" / "profiles" / f"gen_hashes-{edition}.json"
    hashes = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(hashes, dict) or not hashes or any(
            not isinstance(h, str) or not re.fullmatch(r"[0-9a-f]{64}", h) for h in hashes.values()):
        sys.exit(f"invalid generated hash manifest: {edition}")
    return hashes


def validate_reference_gen(gen: Path) -> dict[str, str]:
    expected = read_profile_hashes("741-usa")
    actual = {p.name: sha256(p) for p in gen.iterdir() if p.is_file()}
    if actual != expected:
        sys.exit("generated sources do not match the pinned reference profile (741/USA)")
    return expected


def build_json(build: Path, sdk_lib: Path) -> dict:
    cv = ninja_vars(build, generated_object_line(build))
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


def stage(version: str, build: Path, out_dir: Path, *, toolkit: Path = TOOLKIT,
          deps: Path = DEPS, gen: Path = GEN, toolchain: Path | None = None) -> Path:
    hashes = validate_reference_gen(gen)
    eu_hashes = read_profile_hashes("eu-au")
    if eu_hashes.keys() != hashes.keys() or eu_hashes == hashes:
        sys.exit("invalid Europe/Australia generated hash manifest")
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
    shutil.copytree(toolkit / "tools", rt / "toolkit" / "tools",
                    ignore=shutil.ignore_patterns("output", "__pycache__", "test_*.py", "tests", "*.xbe"))
    shutil.copytree(toolkit / "templates" / "runtime", rt / "toolkit" / "templates" / "runtime")
    lic = rt / "licenses"
    lic.mkdir()
    shutil.copy2(toolkit / "LICENSE", lic / "xboxrecomp-LICENSE.txt")

    # Python (PSF) with capstone (BSD).
    py = rt / "python"
    with zipfile.ZipFile(one("python-*-embed-amd64.zip", deps)) as z:
        z.extractall(py)
    site = py / "Lib" / "site-packages"
    with zipfile.ZipFile(one("capstone-*-win_amd64.whl", deps)) as z:
        z.extractall(site)
    pth = one("python3*._pth", py)
    pth.write_text(pth.read_text(encoding="utf-8").rstrip() + "\nLib\\site-packages\n", encoding="utf-8")
    shutil.copy2(py / "LICENSE.txt", lic / "python-LICENSE.txt") if (py / "LICENSE.txt").exists() else None

    # Compiler (LLVM: Apache-2.0 with LLVM exception; mingw-w64 runtime: ZPL / public domain).
    lm = toolchain or one("llvm-mingw-*-ucrt-x86_64", ROOT / "tools")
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
    (rt / "gen_hashes.json").write_text(json.dumps(hashes, indent=1), encoding="utf-8")
    (rt / "gen_hashes-eu-au.json").write_text(json.dumps(eu_hashes, indent=1), encoding="utf-8")
    eu_host = rt / "sdk" / "lib" / "main-eu-au.o"
    shutil.copy2(build / "CMakeFiles" / "GabrielRecompEuHost.dir" / "src" / "main.c.obj", eu_host)
    commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"],
                            capture_output=True, text=True).stdout.strip()
    host_hashes = {p.name: sha256(p) for p in (rt / "sdk" / "lib").iterdir() if p.is_file()}
    bid = hashlib.sha256(json.dumps([version, commit, cfg, hashes, eu_hashes, host_hashes,
                                    sha256(rt / "prepare" / "prepare.py")], sort_keys=True).encode()).hexdigest()[:16]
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
    ap.add_argument("--toolkit", type=Path, default=TOOLKIT)
    ap.add_argument("--deps", type=Path, default=DEPS)
    ap.add_argument("--gen", type=Path, default=GEN)
    ap.add_argument("--toolchain", type=Path)
    ap.add_argument("--no-zip", action="store_true")
    a = ap.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+", a.version):
        sys.exit("--version must be X.Y.Z")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    staged = stage(a.version, Path(a.build), out, toolkit=a.toolkit.resolve(), deps=a.deps.resolve(),
                   gen=a.gen.resolve(), toolchain=a.toolchain)
    print("staged", staged)
    if not a.no_zip:
        z = make_zip(staged)
        print("zip", z, z.stat().st_size, "bytes", "sha256", sha256(z))
    return 0


if __name__ == "__main__":
    sys.exit(main())
