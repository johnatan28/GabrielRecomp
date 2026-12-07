"""RecompLauncher setup step: build Van Helsing for this PC from the player's own disc.

Run by GabrielRecomp.exe --prepare (never by hand in a release):

    python prepare.py --game=<disc.iso | game folder> --data <data> --runtime <runtime>

The generated C code is game code, so it is never shipped: this step makes it here, from the
player's copy, with the recompiler and the compiler that ship in <runtime>, and checks every
generated file against the hashes of the build that was tested (gen_hashes.json) before it
compiles a line. Output:

    <data>/game/                       the disc's files (the game reads them while it plays)
    <data>/build/GabrielRecomp-game.exe
    <data>/build/prepared.json         written last; RecompLauncher's `done` file
    <data>/logs/prepare.log

Protocol (RecompLauncher docs, "prepare"): no window, no questions; `progress <0..1> <text>`
lines in UTF-8; `wrong-input game <reason>` and a non-zero exit for a wrong copy; the reason a
player can act on printed last.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

EXIT_OK, EXIT_FAILED, EXIT_WRONG_INPUT = 0, 1, 2

# Two exact inputs that reproduce the same generated-code hashes and layout.
SUPPORTED_XBE_SHA256 = "70be617317dc3eaf098c554e2bfe3bebc76d8cba3064c2196c2a59ef7c9c8223"
USA_XBE_SHA256 = "13b112eb0ffd3578d40356a9926ebb08a4e4b5fb15351d1eea0ca557813e8acb"
EU_XBE_SHA256 = "315e87f590cfddfce3e05dcf536749010c9a5df1d1e465fd36ddd82aecbd8680"
EU_HASHES = "gen_hashes-eu-au.json"
EU_HOST_OBJECT = "main-eu-au.o"
RELEASE_NAME = "Van Helsing for the original Xbox (VU-041 build 741)"

GAME_EXE = "GabrielRecomp-game.exe"
MARKER = "prepared.json"
MIN_FREE_BYTES = 4 * 1024 ** 3        # disc files ~2.3 GB + build work ~0.5 GB + margin

PIPELINE = (  # (module, extra args, share of the pipeline's progress)
    ("tools.xbe_parser", ["--json", "{xbe_dir}/default_analysis.json"], 0.01),
    ("tools.disasm", ["-v"], 0.62),
    ("tools.func_id", ["-v"], 0.03),
    ("tools.abi_analysis", ["-v"], 0.04),
    ("tools.recomp", ["--game-name", "Van Helsing", "--all", "--split", "250", "--gen-dir", "{gen}"], 0.30),
)

# Share of the whole step per stage.
P_CHECK, P_UNPACK, P_RECOMP, P_COMPILE, P_LINK = 0.02, 0.18, 0.45, 0.30, 0.05


class StepError(Exception):
    """A failure with a reason a player can act on."""


class WrongInput(StepError):
    pass


# ── output ────────────────────────────────────────────────────────────────────

class Out:
    """stdout for the launcher (UTF-8, line by line), everything also in prepare.log."""

    def __init__(self) -> None:
        self._log = None
        self._lock = threading.Lock()
        try:
            sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
        except (AttributeError, ValueError):
            pass

    def open_log(self, path: Path) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        self._log = open(path, "w", encoding="utf-8", errors="replace")

    def line(self, text: str) -> None:
        with self._lock:
            print(text, flush=True)
            if self._log:
                self._log.write(time.strftime("%H:%M:%S ") + text + "\n")
                self._log.flush()

    def close(self) -> None:
        with self._lock:
            if self._log:
                self._log.close()
                self._log = None

    def log_only(self, text: str) -> None:
        with self._lock:
            if self._log:
                self._log.write(time.strftime("%H:%M:%S ") + text + "\n")
                self._log.flush()

    def progress(self, frac: float, text: str) -> None:
        self.line("progress %.3f %s" % (min(max(frac, 0.0), 1.0), text))


OUT = Out()


# ── helpers ───────────────────────────────────────────────────────────────────

def sha256_file(path: Path) -> str:
    """O(file size) time, O(1) memory."""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def safe_component(name: str) -> bool:
    """A disc-supplied name usable as one path component (no '..', separators or drive)."""
    return name not in ("", ".", "..") and not any(c in name for c in "/\\:")


def same_path(a: Path, b: Path) -> bool:
    try:
        return os.path.normcase(os.path.realpath(a)) == os.path.normcase(os.path.realpath(b))
    except OSError:
        return False


def rmtree(path: Path) -> None:
    if path.exists():
        shutil.rmtree(path, ignore_errors=False)


def build_id(runtime: Path) -> str:
    p = runtime / "build_id.txt"
    if not p.is_file():
        raise StepError("This release is incomplete (runtime/build_id.txt is missing). Reinstall the game.")
    return p.read_text(encoding="utf-8").strip()


def read_marker(data: Path) -> dict | None:
    try:
        return json.loads((data / "build" / MARKER).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def already_built(data: Path, bid: str) -> bool:
    m = read_marker(data)
    if not m or m.get("build_id") != bid or not xbe_is_supported(m.get("xbe_sha256")):
        return False
    try:
        return ((data / "build" / GAME_EXE).is_file()
                and sha256_file(data / "game" / "default.xbe") == m["xbe_sha256"])
    except OSError:
        return False  # A broken cache must not block a valid replacement copy.


def xbe_is_supported(digest: object) -> bool:
    return digest in (SUPPORTED_XBE_SHA256, USA_XBE_SHA256, EU_XBE_SHA256)


def require_profile(runtime: Path, digest: str) -> None:
    if digest == EU_XBE_SHA256 and not all(p.is_file() for p in
            (runtime / EU_HASHES, runtime / "sdk" / "lib" / EU_HOST_OBJECT)):
        raise StepError("This release is incomplete (Europe/Australia profile is missing). Reinstall the game.")


# ── stage 1: the player's copy ────────────────────────────────────────────────

def open_iso(iso_path: Path, runtime: Path):
    sys.path.insert(0, str(runtime / "toolkit"))
    from tools.xiso.xdvdfs import Xiso, XisoError  # noqa: E402  (shipped toolkit, MIT)
    try:
        return Xiso(str(iso_path)), XisoError
    except (XisoError, OSError, ValueError) as e:
        raise WrongInput("That file is not an Xbox disc image (%s). Choose the .iso made from your "
                         "Van Helsing disc." % e)


def check_input(game: Path, runtime: Path, tmp: Path, *, report=None) -> str:
    """Refuse anything but the supported release before writing to <data>."""
    image_size = None
    if game.is_dir():
        kind = "folder"
        xbe = game / "default.xbe"
        if not xbe.is_file():
            raise WrongInput("No default.xbe in that folder. Choose the .iso made from your Van Helsing disc.")
        xbe_size = xbe.stat().st_size
        digest = sha256_file(xbe)
    elif game.is_file():
        kind = "disc-image"
        image_size = game.stat().st_size
        iso, XisoError = open_iso(game, runtime)
        with iso:
            try:
                e = iso.find("default.xbe", "")
                if e is None or e.is_dir:
                    raise WrongInput("That disc image has no default.xbe: it is not an Xbox game disc.")
                tmp.mkdir(parents=True, exist_ok=True)
                with tempfile.TemporaryDirectory(prefix="gabrielrecomp-xbe-", dir=tmp) as work:
                    probe = Path(work) / "default.xbe"
                    iso.extract(e, str(probe))
                    xbe_size = e.size
                    digest = sha256_file(probe)
            except XisoError:
                raise WrongInput("Could not read default.xbe from that disc image. Check your dump.") from None
    else:
        raise WrongInput("The game file was not found: %s" % game)
    if report is not None:
        line = f"Copy check: input={kind} xbe_bytes={xbe_size} xbe_sha256={digest}"
        if image_size is not None:
            line += f" image_bytes={image_size}"
        report(line)
    if not xbe_is_supported(digest):
        raise WrongInput("This copy is not the supported release: its default.xbe does not match the "
                         "tested build. Share the copy-check details or prepare.log when reporting this.")
    return digest


def copy_game(game: Path, data: Path, runtime: Path, base: float, digest: str) -> None:
    dest = data / "game"
    if same_path(game, dest):
        if sha256_file(dest / "default.xbe") != digest:
            raise StepError("The game files changed while they were copied. Try again.")
        OUT.progress(base + P_UNPACK, "Game files already in place")
        return
    part = data / "game.partial"
    rmtree(part)
    part.mkdir(parents=True)
    if game.is_dir():
        files = [p for p in game.rglob("*") if p.is_file()]
        total = sum(p.stat().st_size for p in files) or 1
        done, last = 0, 0.0
        for p in files:
            rel = p.relative_to(game)
            (part / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, part / rel)
            done += p.stat().st_size
            if time.monotonic() - last > 1.0:
                last = time.monotonic()
                OUT.progress(base + P_UNPACK * done / total, "Copying the game files")
    else:
        iso, XisoError = open_iso(game, runtime)
        with iso:
            try:
                entries = list(iso.walk())
            except (XisoError, RecursionError, UnicodeError) as e:   # looping or torn directory tree
                raise WrongInput("That disc image is damaged (%s). Make a new image of your disc."
                                 % type(e).__name__)
            total = sum(e.size for _, e in entries) or 1
            done, last = 0, 0.0
            for d, e in entries:
                parts = (d.split("/") if d else []) + [e.name]
                if not all(safe_component(p) for p in parts):
                    OUT.line("skipping unsafe disc path: %r" % "/".join(parts))
                    continue
                target = part.joinpath(*parts)
                target.parent.mkdir(parents=True, exist_ok=True)
                iso.extract(e, str(target))
                done += e.size
                if time.monotonic() - last > 1.0:
                    last = time.monotonic()
                    OUT.progress(base + P_UNPACK * done / total, "Unpacking your disc")
    if sha256_file(part / "default.xbe") != digest:
        raise StepError("The game files changed while they were copied. Try again.")
    rmtree(dest)
    part.rename(dest)


# ── stage 2: recompile ────────────────────────────────────────────────────────

def run_logged(cmd: list[str], cwd: Path, what: str, on_line=None) -> None:
    """Run cmd with no window; its output goes to the log, a heartbeat to the launcher."""
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    OUT.log_only("$ " + " ".join(cmd))
    proc = subprocess.Popen(cmd, cwd=str(cwd), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL, creationflags=flags,
                            encoding="utf-8", errors="replace")
    tail: list[str] = []
    for raw in proc.stdout:
        line = raw.rstrip()
        OUT.log_only(line)
        tail = (tail + [line])[-15:]
        if on_line:
            on_line(line)
    rc = proc.wait()
    if rc != 0:
        for line in tail:
            OUT.line(line)
        raise StepError("%s failed (exit code %d). Full log: logs\\prepare.log" % (what, rc))


def recompile(data: Path, runtime: Path, base: float) -> Path:
    work = data / "build" / "work"
    rmtree(work)
    tk = work / "tk"
    shutil.copytree(runtime / "toolkit", tk, ignore=shutil.ignore_patterns("output", "__pycache__"))
    (tk / "tools" / "disasm" / "output").mkdir(exist_ok=True)
    xbe_dir = work / "xbe"
    xbe_dir.mkdir()
    shutil.copy2(data / "game" / "default.xbe", xbe_dir / "default.xbe")
    gen = work / "gen"
    py = [sys.executable, "-X", "utf8", str(Path(__file__).resolve()), "--run-module"]
    done = 0.0
    for module, extra, share in PIPELINE:
        args = [a.format(xbe_dir=xbe_dir, gen=gen) for a in extra]
        start = base + P_RECOMP * done
        OUT.progress(start, "Recompiling the game code (%s)" % module.split(".")[-1])
        beat = {"t": time.monotonic()}

        def heartbeat(_line, start=start, module=module, beat=beat):
            if time.monotonic() - beat["t"] > 20:
                beat["t"] = time.monotonic()
                OUT.progress(start, "Recompiling the game code (%s, still working)" % module.split(".")[-1])

        run_logged(py + [str(tk), module, str(xbe_dir / "default.xbe")] + args, tk, module, heartbeat)
        done += share
    # The recompiler writes the functions; the shared header comes from its template.
    shutil.copy2(tk / "templates" / "runtime" / "recomp_types.h", gen / "recomp_types.h")
    return gen


def verify_generated(gen: Path, runtime: Path, digest: str = SUPPORTED_XBE_SHA256) -> list[Path]:
    """Every generated file must be byte-identical to the build that was tested."""
    expected = json.loads((runtime / (EU_HASHES if digest == EU_XBE_SHA256 else "gen_hashes.json")).read_text(encoding="utf-8"))
    got = {p.name: sha256_file(p) for p in gen.iterdir() if p.is_file()}
    missing = sorted(set(expected) - set(got))
    extra = sorted(set(got) - set(expected))
    changed = sorted(n for n in expected if n in got and got[n] != expected[n])
    if missing or extra or changed:
        OUT.log_only("gen mismatch: missing=%s extra=%s changed=%s" % (missing, extra, changed))
        raise StepError("The recompiled code does not match the tested build (%d missing, %d extra, "
                        "%d different). Please report this with logs\\prepare.log."
                        % (len(missing), len(extra), len(changed)))
    return sorted(gen / n for n in expected if n.endswith(".c"))


# ── stage 3: compile and link ─────────────────────────────────────────────────

def compile_flags(runtime: Path) -> dict:
    return json.loads((runtime / "sdk" / "build.json").read_text(encoding="utf-8"))


def compiler(runtime: Path) -> str:
    cc = runtime / "toolchain" / "bin" / "x86_64-w64-mingw32-clang.exe"
    if not cc.is_file():
        raise StepError("This release is incomplete (the compiler is missing). Reinstall the game.")
    return str(cc)


def physical_memory_bytes() -> int:
    try:
        import ctypes

        class MS(ctypes.Structure):
            _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                        ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                        ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                        ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                        ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
        ms = MS()
        ms.dwLength = ctypes.sizeof(MS)
        if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(ms)):
            return int(ms.ullAvailPhys)
    except Exception:
        pass
    return 4 * 1024 ** 3


def compile_all(sources: list[Path], data: Path, runtime: Path, base: float) -> list[Path]:
    cfg = compile_flags(runtime)
    cc = compiler(runtime)
    objdir = data / "build" / "work" / "obj"
    objdir.mkdir(parents=True, exist_ok=True)
    inc = ["-I" + str(sources[0].parent)] + ["-I" + str(runtime / "sdk" / d) for d in cfg["include_dirs"]]
    # One clang on a 1.3 MB generated file peaks well under 1.5 GB; keep that much free per job.
    jobs = max(1, min(os.cpu_count() or 1, physical_memory_bytes() // (1536 * 1024 ** 2)))
    OUT.log_only("compiling %d files with %d jobs" % (len(sources), jobs))
    lock = threading.Lock()
    state = {"n": 0}

    def one(src: Path) -> Path:
        obj = objdir / (src.stem + ".o")
        run_logged([cc] + cfg["cflags"] + inc + ["-c", str(src), "-o", str(obj)], objdir, "Compiling " + src.name)
        with lock:
            state["n"] += 1
            OUT.progress(base + P_COMPILE * state["n"] / len(sources),
                         "Compiling the game code (%d of %d)" % (state["n"], len(sources)))
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        return list(ex.map(one, sources))


def profile_link_objects(objects: list[str], digest: str) -> list[str]:
    if digest != EU_XBE_SHA256:
        return objects
    if objects.count("main.o") != 1:
        raise StepError("This release is incomplete (the host object list is invalid). Reinstall the game.")
    return [EU_HOST_OBJECT if o == "main.o" else o for o in objects]


def link(objs: list[Path], data: Path, runtime: Path, digest: str = SUPPORTED_XBE_SHA256) -> Path:
    cfg = compile_flags(runtime)
    sdk_lib = runtime / "sdk" / "lib"
    out = data / "build" / (GAME_EXE + ".partial")
    cmd = ([compiler(runtime)] + cfg["ldflags"] + ["-L" + str(sdk_lib), "-o", str(out)]
           + [str(sdk_lib / o) for o in profile_link_objects(cfg["objects"], digest)] + [str(o) for o in objs]
           + [str(sdk_lib / a) if a.endswith(".a") and not a.startswith("-") else a for a in cfg["libs"]])
    run_logged(cmd, data / "build", "Linking the game")
    final = data / "build" / GAME_EXE
    if final.exists():
        final.unlink()
    out.rename(final)
    return final


# ── main ──────────────────────────────────────────────────────────────────────

def prepare(game: Path, data: Path, runtime: Path) -> int:
    bid = build_id(runtime)
    OUT.progress(0.0, "Checking your copy")
    if already_built(data, bid) and (same_path(game, data / "game") or not game.exists()
                                     or _input_matches(game, runtime, data)):
        OUT.progress(1.0, "Already built")
        return EXIT_OK
    tmp = Path(os.environ.get("TEMP") or (data / "build" / "tmp"))
    digest = check_input(game, runtime, tmp, report=OUT.log_only)
    require_profile(runtime, digest)
    free = shutil.disk_usage(data).free
    if free < MIN_FREE_BYTES:
        raise StepError("Not enough free space on the game's drive: %.1f GB free, about %.0f GB needed."
                        % (free / 1024 ** 3, MIN_FREE_BYTES / 1024 ** 3))
    marker = data / "build" / MARKER
    if marker.exists():
        marker.unlink()          # a build cut short must never look finished
    # Older stubs can mistake a leftover executable for a completed install.
    # Do not touch the retained copy until the old executable is gone.
    (data / "build" / GAME_EXE).unlink(missing_ok=True)
    (data / "build").mkdir(parents=True, exist_ok=True)
    base = P_CHECK
    copy_game(game, data, runtime, base, digest)
    base += P_UNPACK
    gen = recompile(data, runtime, base)
    base += P_RECOMP
    OUT.progress(base, "Checking the recompiled code")
    sources = verify_generated(gen, runtime, digest)
    objs = compile_all(sources, data, runtime, base)
    base += P_COMPILE
    OUT.progress(base, "Linking the game")
    exe = link(objs, data, runtime, digest)
    marker.write_text(json.dumps({"build_id": bid, "xbe_sha256": digest,
                                  "exe_sha256": sha256_file(exe),
                                  "built": time.strftime("%Y-%m-%dT%H:%M:%S")}, indent=1), encoding="utf-8")
    rmtree(data / "build" / "work")
    OUT.progress(1.0, "Ready to play")
    return EXIT_OK


def _input_matches(game: Path, runtime: Path, data: Path) -> bool:
    """Rebuild only when the player picked a different copy."""
    marker = read_marker(data)
    if not marker:
        return False
    try:
        digest = check_input(game, runtime, data / "build" / "tmp")
        return digest == marker.get("xbe_sha256")
    except StepError:
        return False


def run_module(argv: list[str]) -> int:
    """--run-module <toolkit> <module> args...: the embeddable Python ignores PYTHONPATH and the
    working directory, so the toolkit's steps are started through here."""
    import runpy
    tk, module, rest = argv[0], argv[1], argv[2:]
    sys.path.insert(0, tk)
    sys.argv = [module] + rest
    try:
        runpy.run_module(module, run_name="__main__", alter_sys=True)
    except SystemExit as e:
        return e.code if isinstance(e.code, int) else (0 if e.code is None else 1)
    return 0


def check_only(game: Path, runtime: Path) -> int:
    """--check: is this the supported copy? Reads the copy, writes nothing that stays."""
    with tempfile.TemporaryDirectory(prefix="gabrielrecomp-check-") as tmp:
        digest = check_input(game, runtime, Path(tmp), report=OUT.line)
    require_profile(runtime, digest)
    edition = ("Van Helsing for the original Xbox (Europe/Australia)" if digest == EU_XBE_SHA256 else
               "Van Helsing for the original Xbox (USA)" if digest == USA_XBE_SHA256 else RELEASE_NAME)
    OUT.line("ok " + edition)
    return EXIT_OK


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] == ["--run-module"]:
        return run_module(argv[1:])
    ap = argparse.ArgumentParser(prog="prepare")
    ap.add_argument("--check", action="store_true", help="only check the copy; needs no --data")
    ap.add_argument("--game", required=True)
    ap.add_argument("--data")
    ap.add_argument("--runtime", required=True)
    a = ap.parse_args(argv)
    if a.check:
        game, runtime = Path(a.game), Path(a.runtime)
        if not (game.is_absolute() and runtime.is_absolute()):
            OUT.line("--game and --runtime must be absolute paths")
            return EXIT_FAILED
        try:
            return check_only(game, runtime)
        except WrongInput as e:
            OUT.line("wrong-input game %s" % e)
            return EXIT_WRONG_INPUT
        except StepError as e:
            OUT.line(str(e))
            return EXIT_FAILED
        except OSError as e:
            OUT.line("wrong-input game That copy could not be read (%s)." % e)
            return EXIT_WRONG_INPUT
    if not a.data:
        OUT.line("--data is required")
        return EXIT_FAILED
    game, data, runtime = Path(a.game), Path(a.data), Path(a.runtime)
    if not (game.is_absolute() and data.is_absolute() and runtime.is_absolute()):
        OUT.line("--game, --data and --runtime must be absolute paths")
        return EXIT_FAILED
    try:
        data.mkdir(parents=True, exist_ok=True)
        OUT.open_log(data / "logs" / "prepare.log")
        return prepare(game, data, runtime)
    except WrongInput as e:
        OUT.line("wrong-input game %s" % e)
        return EXIT_WRONG_INPUT
    except StepError as e:
        OUT.line(str(e))
        return EXIT_FAILED
    except OSError as e:
        OUT.line("A file could not be read or written: %s" % e)
        return EXIT_FAILED
    finally:
        OUT.close()


if __name__ == "__main__":
    sys.exit(main())
