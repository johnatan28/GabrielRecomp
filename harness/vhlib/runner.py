"""Reproducible runs: scenario + profile -> real process -> log -> facts -> checks -> verdict -> evidence.

Guarantees (each locked by a test in harness/tests):
- The child gets a SCRUBBED environment: no RECOMP_*/VH_* from the host leaks in, so a run is
  reproducible from its manifest alone.
- Launches need a build with isolated partition images (ISOLATION_MARKER); older builds are BLOCKED.
- Only our own process tree is killed (`taskkill /PID <pid> /T /F`, never by image name). Another
  GabrielRecomp.exe already running (a playtest) -> the run is BLOCKED, not interrupted.
  If the process table cannot be read, that is BLOCKED_UNKNOWN: unknown is never free.
- run_manifest.json is written on EVERY exit path (blocked, invalid, crash, cancel).
"""
from __future__ import annotations

import csv
import importlib.util
import io
import os
import shutil
import subprocess
import sys
import time
from collections.abc import Mapping
from pathlib import Path

from . import __version__, audio, checks, pad
from .common import (DEFAULT_EXE, HARNESS, ROOT, RUNS, HarnessError, append_ledger, filter_env,
                     git_state, load_toml, read_json, rel, safe_id, sha256_file, utc_now, write_json)
from .logparse import parse_file

SCENARIOS = HARNESS / "scenarios"
PROFILES = HARNESS / "profiles.toml"
BASELINES = HARNESS / "baselines"
IMAGE = "GabrielRecomp.exe"
MAX_SAVE_DIR_LEN = 140          # the toolkit rejects RECOMP_SAVE_DIR longer than MAX_PATH-96 = 164


# Compiled into builds whose main.c passes RECOMP_PARTITION_ROOT to the toolkit and refuses a
# non-absolute one (src/vh_launch.c). Older builds put the partition images in the shared
# %LOCALAPPDATA%\xboxrecomp folder whatever RECOMP_SAVE_DIR says, so they must not be launched.
ISOLATION_MARKER = b"GabrielRecomp-isolated-roots-v1"
MARKER_CHUNK = 1 << 20


def exe_has_isolation_marker(exe: Path) -> bool:
    """One pass over the file, O(size) time and O(MARKER_CHUNK) memory; a marker split across
    two reads is still found because the previous chunk's tail is kept."""
    keep = len(ISOLATION_MARKER) - 1
    tail = b""
    try:
        with open(exe, "rb") as f:
            while chunk := f.read(MARKER_CHUNK):
                if ISOLATION_MARKER in tail + chunk:
                    return True
                tail = chunk[-keep:]
    except OSError:
        return False
    return False


def partition_preflight(exe: Path | None = None, exe_cmd: list[str] | None = None) -> None:
    """Deny a launch unless the binary is one that keeps partition images in the run's own folder."""
    if exe_cmd:
        raise HarnessError("BLOCKED: partition isolation cannot be verified for a custom command (exe_cmd)")
    exe = Path(exe) if exe else DEFAULT_EXE
    if not exe_has_isolation_marker(exe):
        raise HarnessError(f"BLOCKED: {rel(exe)} is not a build with isolated partition images "
                           f"(marker missing); rebuild before launching the game")

# Host variables a child legitimately needs (DLL search, temp, profile dirs). Nothing else is inherited.
HOST_ENV_KEEP = ("SystemRoot", "SYSTEMROOT", "windir", "PATH", "PATHEXT", "TEMP", "TMP", "USERPROFILE",
                 "LOCALAPPDATA", "APPDATA", "USERNAME", "ProgramData", "ProgramFiles", "ProgramFiles(x86)",
                 "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS", "OS", "ComSpec", "HOMEDRIVE", "HOMEPATH")


# --- loading -------------------------------------------------------------------------------------

def list_scenarios() -> list[str]:
    return sorted(p.stem for p in SCENARIOS.glob("*.toml"))


def load_profiles() -> dict:
    return load_toml(PROFILES).get("profiles", {})


def load_scenario(name: str) -> dict:
    safe_id(name, "scenario id")
    scn = load_toml(SCENARIOS / f"{name}.toml")
    scn.setdefault("id", name)
    errs = validate_scenario(scn, name)
    if errs:
        raise HarnessError("invalid scenario %s:\n  - %s" % (name, "\n  - ".join(errs)))
    return scn


def validate_scenario(scn: dict, name: str | None = None) -> list[str]:
    """Contract validation: ALL problems reported at once, before anything runs."""
    errs = []
    if name and scn.get("id") != name:
        errs.append(f"id {scn.get('id')!r} does not match file name {name!r}")
    try:
        d = float(scn.get("duration_s", 0))
        if not 2 <= d <= 3600:
            errs.append("duration_s must be between 2 and 3600")
    except (TypeError, ValueError):
        errs.append("duration_s must be a number")
    if scn.get("profile", "dev") not in load_profiles():
        errs.append(f"unknown profile {scn.get('profile')!r}")
    seed = scn.get("save_seed")
    if seed:
        sp = (ROOT / seed).resolve()
        if ROOT not in sp.parents:
            errs.append("save_seed must be inside the repo")
    for key in scn.get("env", {}):
        if not key.startswith(("RECOMP_", "VH_")):
            errs.append(f"env {key}: only RECOMP_* and VH_* may be set")
    for k in ("RECOMP_SAVE_DIR", "RECOMP_PARTITION_ROOT"):
        if k in scn.get("env", {}):
            errs.append(f"env {k} is owned by the harness (isolated save per run)")
    for s in scn.get("screenshots_at_s", []):
        if not isinstance(s, (int, float)) or s <= 0 or s >= scn.get("duration_s", 0):
            errs.append(f"screenshots_at_s entry {s!r} must be inside (0, duration_s)")
    for m in scn.get("milestone", []):
        if "name" not in m or "regex" not in m:
            errs.append("milestone needs name and regex")
    errs += pad.validate(scn)
    errs += checks.validate_specs(scn.get("check", []))
    for c in scn.get("check", []):
        if c.get("id") == "milestone" and c.get("name") not in {m.get("name") for m in scn.get("milestone", [])}:
            errs.append(f"check milestone:{c.get('name')} has no [[milestone]] definition")
    return errs


def build_env(scn: dict, profile: str | None, save_dir: Path, host: Mapping[str, str] | None = None,
              pad_file: Path | None = None) -> dict:
    src: Mapping[str, str] = os.environ if host is None else host
    env = {k: src[k] for k in HOST_ENV_KEEP if k in src}
    prof = load_profiles()[profile or scn.get("profile", "dev")]
    env.update({k: str(v) for k, v in prof.get("env", {}).items()})
    env.update({k: str(v) for k, v in scn.get("env", {}).items()})
    if pad_file:
        env["RECOMP_PAD_SCRIPT"] = "@" + str(pad_file)
    if scn.get("mute"):
        env["RECOMP_HEADLESS"] = "1"
    env = {k: v.replace("{run}", str(save_dir.parent)) for k, v in env.items()}   # e.g. RECOMP_AUDIO_WAV = "{run}\audio.wav"
    # Harness-owned roots override values supplied by profiles or scenarios.
    env["RECOMP_SAVE_DIR"] = str(save_dir)
    env["RECOMP_PARTITION_ROOT"] = str(save_dir.parent / "partitions")
    return env


# --- process table -------------------------------------------------------------------------------

def running_instances(image: str = IMAGE) -> list[int] | None:
    """PIDs of running `image`; None when the process table cannot be read (=> unknown, not free)."""
    try:
        r = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {image}", "/FO", "CSV", "/NH"],
                           capture_output=True, text=True, errors="replace", timeout=20, check=False)
    except (OSError, subprocess.SubprocessError):
        return None
    if r.returncode != 0:
        return None
    pids = []
    for row in csv.reader(io.StringIO(r.stdout)):
        if len(row) >= 2 and row[0].lower() == image.lower():
            pids.append(int(row[1]))
    return pids


def kill_tree(pid: int) -> None:
    subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, check=False, timeout=30)


# --- exe provenance ------------------------------------------------------------------------------

def source_files() -> list[Path]:
    out = [ROOT / "CMakeLists.txt"]
    for pat in ("src/**/*.c", "src/**/*.h", "src/**/*.cpp"):
        out += [p for p in ROOT.glob(pat) if "recomp/gen" not in p.as_posix()]
    return [p for p in out if p.exists()]


def exe_freshness(exe: Path) -> dict:
    if not exe.exists():
        return {"exists": False, "stale": None}
    srcs = source_files()
    newest = max(srcs, key=lambda p: p.stat().st_mtime) if srcs else None
    return {
        "exists": True, "size": exe.stat().st_size, "mtime": exe.stat().st_mtime,
        "newest_source": rel(newest) if newest else None,
        "newest_source_mtime": newest.stat().st_mtime if newest else None,
        "stale": bool(newest and newest.stat().st_mtime > exe.stat().st_mtime + 2),
    }


# --- screenshots ---------------------------------------------------------------------------------

def _load_grab():
    spec = importlib.util.spec_from_file_location("vh_grab_window", ROOT / "scripts" / "grab_window.py")
    if not spec or not spec.loader:
        return None
    mod = importlib.util.module_from_spec(spec)
    try:
        spec.loader.exec_module(mod)
    except ImportError:          # Pillow missing
        return None
    return mod.grab


# --- the run -------------------------------------------------------------------------------------

def _run_id(scn_id: str, tag: str | None) -> str:
    stamp = utc_now().strftime("%y%m%d-%H%M%S")
    return safe_id(f"{stamp}-{scn_id}" + (f"-{tag}" if tag else ""), "run id")


def load_baseline(scn_id: str) -> dict | None:
    p = BASELINES / f"{scn_id}.json"
    return read_json(p) if p.exists() else None


def run_scenario(scn_name: str, *, profile: str | None = None, exe: Path | None = None,
                 exe_cmd: list[str] | None = None, tag: str | None = None, duration: float | None = None,
                 shots: bool = True, preflight: bool = True, runs_dir: Path | None = None,
                 grab=None, host_env: Mapping[str, str] | None = None, extra_checks: list[dict] | None = None,
                 bug_id: str | None = None) -> dict:
    """Run one scenario. Always returns a result dict and always writes run_manifest.json."""
    runs_dir = runs_dir or RUNS
    started = utc_now()
    scn = load_scenario(scn_name)
    if duration:
        scn["duration_s"] = float(duration)
    extra_checks = list(extra_checks or [])
    errs = checks.validate_specs(extra_checks)
    if errs:
        raise HarnessError("invalid extra checks: " + "; ".join(errs))
    planned = float(scn["duration_s"])
    run_id = _run_id(scn["id"], tag)
    run_dir = runs_dir / run_id
    run_dir.mkdir(parents=True, exist_ok=False)
    log_path = run_dir / "run.log"
    exe = Path(exe) if exe else DEFAULT_EXE
    cmd = exe_cmd or [str(exe)]
    save_dir = run_dir / "save"
    manifest: dict = {
        "schema": 1, "harness_version": __version__, "run_id": run_id, "level": "L2" if not exe_cmd else "L0",
        "scenario": scn["id"], "scenario_sha256": None, "bug": bug_id, "profile": profile or scn.get("profile", "dev"),
        "planned_s": planned, "started_utc": started.isoformat(), "git": git_state(),
        "expect_verdict": scn.get("expect_verdict"),
        "exe": {"path": rel(exe), **(exe_freshness(exe) if not exe_cmd else {"fake": True})},
        "env": {}, "ended_by": None, "exit_code": None, "duration_s": None, "visual_verdict": "PENDING_HUMAN"
        if scn.get("screenshots_at_s") and shots else "NOT_APPLICABLE",
    }
    scn_file = SCENARIOS / f"{scn['id']}.toml"
    if scn_file.exists():
        manifest["scenario_sha256"] = sha256_file(scn_file)

    def finish(verdict: str, results: list[dict], facts: dict | None, blocked_reason: str | None = None) -> dict:
        manifest["ended_utc"] = utc_now().isoformat()
        manifest["verdict"] = verdict
        if blocked_reason:
            manifest["blocked_reason"] = blocked_reason
        res = {"run_id": run_id, "verdict": verdict, "checks": results, "ended_by": manifest["ended_by"],
               "dir": str(run_dir)}
        write_json(run_dir / "result.json", res)
        if facts is not None:
            write_json(run_dir / "facts.json", facts)
        if log_path.exists():
            manifest["log"] = {"path": "run.log", "bytes": log_path.stat().st_size, "sha256": sha256_file(log_path)}
        write_json(run_dir / "run_manifest.json", manifest)
        from .report import render_run_summary
        (run_dir / "summary.md").write_text(render_run_summary(manifest, res, facts), encoding="utf-8")
        append_ledger({"run_id": run_id, "scenario": scn["id"], "verdict": verdict, "level": manifest["level"],
                       "commit": manifest["git"]["commit"], "dirty": manifest["git"]["dirty"],
                       "ended_utc": manifest["ended_utc"]})
        return res

    def blocked(reason: str) -> dict:
        manifest["ended_by"] = "blocked"
        return finish("BLOCKED", [{"id": "preflight", "state": checks.BLOCKED, "detail": reason}], None, reason)

    # ---- preflight ----
    try:
        partition_preflight(exe, exe_cmd)
    except HarnessError as e:
        return blocked(str(e))
    if not exe_cmd and not exe.exists():
        return blocked(f"exe not found: {rel(exe)} (build it first; see AGENTS.md section 3)")
    if not exe_cmd and not (ROOT / "game" / "default.xbe").exists():
        return blocked("game/default.xbe missing: the dump is not in game/ (clean-room: the harness never fetches it)")
    if len(str(save_dir)) > MAX_SAVE_DIR_LEN:
        return blocked(f"save dir path too long ({len(str(save_dir))} > {MAX_SAVE_DIR_LEN}); the toolkit would ignore it")
    if preflight:
        pids = running_instances()
        if pids is None:
            return blocked("BLOCKED_UNKNOWN: cannot read the process table; not assuming no game is running")
        if pids:
            return blocked(f"{IMAGE} already running (pid {', '.join(map(str, pids))}): not interrupting it")

    # ---- seed the isolated save ----
    save_dir.mkdir(parents=True)
    seed = scn.get("save_seed")
    if seed:
        sp = ROOT / seed
        if not sp.is_dir():
            return blocked(f"save_seed {seed} does not exist (copy a checkpoint there first)")
        shutil.copytree(sp, save_dir / "UDATA", dirs_exist_ok=True)
        manifest["save_seed"] = seed

    pad_text = pad.build(scn)
    pad_file = None
    if pad_text:
        pad_file = run_dir / "pad.txt"
        pad_file.write_bytes((pad_text + "\n").encode("utf-8"))
        manifest["pad_sha256"] = sha256_file(pad_file)
        manifest["pad_entries"] = len(pad_text.splitlines())
    env = build_env(scn, profile, save_dir, host_env, pad_file)
    # Portable manifest: no machine paths in evidence.
    manifest["env"] = {k: v.replace(str(run_dir), "<run>") for k, v in filter_env(env).items()}
    shot_times = sorted(scn.get("screenshots_at_s", [])) if shots else []
    grab = grab or (_load_grab() if shot_times else None)
    shots_dir = run_dir / "shots"
    taken: list[Path] = []

    # ---- launch ----
    t0 = time.monotonic()
    ended_by, exit_code, cancelled = "duration", None, False
    errlog = open(log_path, "wb")
    try:
        proc = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=errlog,
                                stdin=subprocess.DEVNULL, creationflags=getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
    except OSError as e:
        errlog.close()
        return blocked(f"could not start the process: {e}")
    manifest["pid"] = proc.pid
    stall_secs = float(scn.get("stall_secs", 90))
    last_size, last_change = 0, t0
    try:
        while True:
            now = time.monotonic()
            el = now - t0
            rc = proc.poll()
            if rc is not None:
                ended_by, exit_code = "exit", rc
                break
            if el >= planned:
                break
            sz = log_path.stat().st_size
            if sz != last_size:
                last_size, last_change = sz, now
            elif now - last_change >= stall_secs:
                ended_by = "stalled"
                break
            while shot_times and el >= shot_times[0]:
                t = shot_times.pop(0)
                if grab:
                    shots_dir.mkdir(exist_ok=True)
                    out = shots_dir / f"t{int(t):04d}.png"
                    try:
                        if grab(str(out)):
                            taken.append(out)
                    except Exception as e:      # screenshots are evidence, never a reason to abort the run
                        manifest.setdefault("shot_errors", []).append(f"t={t}: {type(e).__name__}: {e}")
            time.sleep(0.25)
    except KeyboardInterrupt:
        cancelled = True
        ended_by = "cancelled"
    finally:
        if proc.poll() is None:
            kill_tree(proc.pid)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                manifest["kill_warning"] = "process still alive 20s after taskkill"
        errlog.close()
    dur = time.monotonic() - t0
    manifest.update({"ended_by": ended_by, "exit_code": exit_code, "duration_s": round(dur, 1),
                     "shots": [rel(p) for p in taken]})

    # ---- measure + judge (re-read from disk; the process's own claims are not used) ----
    ms = [(m["name"], m["regex"]) for m in scn.get("milestone", [])]
    facts = parse_file(log_path, ms)
    specs = list(scn.get("check", [])) + extra_checks
    base = load_baseline(scn["id"])
    audio_res = None
    wav = run_dir / "audio.wav"
    if wav.exists() and wav.stat().st_size > 44:
        try:
            audio_res = audio.analyze(wav)
            (run_dir / "audio_report.txt").write_text(audio.render(audio_res) + chr(10), encoding="utf-8")
            manifest["audio"] = {k: audio_res[k] for k in ("duration_s", "channels", "asymmetric")}
        except (ValueError, OSError, EOFError) as e:      # truncated WAV after a kill etc.
            manifest["audio"] = {"error": str(e)}
    ctx = checks.Ctx(ended_by=ended_by, exit_code=exit_code, duration_s=dur, planned_s=planned,
                     screenshots=taken, baseline=base, exe_stale=manifest["exe"].get("stale"), audio=audio_res)
    results = checks.evaluate(facts, specs, ctx)
    verdict = checks.verdict(results, cancelled)
    if verdict == "COMPLETED" and manifest["exe"].get("stale"):
        verdict = "COMPLETED_WITH_WARNINGS"
        results.append({"id": "exe_fresh", "state": checks.WARN,
                        "detail": "exe is older than its sources: result may not reflect the current tree"})
    return finish(verdict, results, facts)
