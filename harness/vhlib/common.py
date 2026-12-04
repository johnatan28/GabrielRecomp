"""Paths, TOML/JSON helpers, git/exe provenance. No game data is ever read here."""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
import tomllib
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / "harness"
OUT = ROOT / "logs" / "harness"          # git-ignored (logs/)
RUNS = OUT / "runs"
PLAYTESTS = OUT / "playtests"
LEDGER = OUT / "ledger.jsonl"
DEFAULT_EXE = ROOT / "build" / "Release" / "GabrielRecomp.exe"
TOOLKIT = ROOT / "tools" / "xboxrecomp"

ID_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]{0,63}$")
# Only these variables are ever recorded in a manifest or passed from a profile:
# nothing else from the host environment can leak into evidence.
ENV_ALLOWED = re.compile(r"^(RECOMP_|VH_|XBOX_)[A-Z0-9_]+$")


class HarnessError(Exception):
    """A user-facing error: bad id, missing file, invalid contract."""


def safe_id(value: str, what: str = "id") -> str:
    if not isinstance(value, str) or not ID_RE.match(value) or ".." in value:
        raise HarnessError(f"invalid {what} {value!r} (letters, digits, _ . - only)")
    return value


def load_toml(path: Path) -> dict:
    try:
        with open(path, "rb") as f:
            return tomllib.load(f)
    except FileNotFoundError:
        raise HarnessError(f"file not found: {path}") from None
    except tomllib.TOMLDecodeError as e:
        raise HarnessError(f"invalid TOML in {path}: {e}") from None


def write_json(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2, sort_keys=True, default=str) + "\n", encoding="utf-8")


def read_json(path: Path):
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise HarnessError(f"file not found: {path}") from None
    except json.JSONDecodeError as e:
        raise HarnessError(f"invalid JSON in {path}: {e}") from None


def append_ledger(entry: dict) -> None:
    LEDGER.parent.mkdir(parents=True, exist_ok=True)
    with open(LEDGER, "a", encoding="utf-8") as f:
        f.write(json.dumps(entry, sort_keys=True, default=str) + "\n")


def sha256_file(path: Path, chunk: int = 1 << 20) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while block := f.read(chunk):
            h.update(block)
    return h.hexdigest()


def sha256_text(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def utc_now() -> datetime:
    return datetime.now(timezone.utc)


def git(*args: str, cwd: Path = ROOT) -> str:
    """Read-only git helper. Returns "" if git fails (provenance is best effort, never fatal)."""
    try:
        r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, errors="replace",
                           timeout=30, check=False)
    except (OSError, subprocess.SubprocessError):
        return ""
    return r.stdout.rstrip() if r.returncode == 0 else ""


def git_state() -> dict:
    porcelain = git("status", "--porcelain")
    dirty = [ln[3:] for ln in porcelain.splitlines() if ln.strip()]
    tk_dirty = ([ln for ln in git("status", "--porcelain", cwd=TOOLKIT).splitlines() if ln.strip()]
                if TOOLKIT.exists() else [])
    return {
        "commit": git("rev-parse", "HEAD"),
        "branch": git("rev-parse", "--abbrev-ref", "HEAD"),
        "dirty": bool(dirty),
        "dirty_files": dirty[:50],
        "toolkit_commit": git("rev-parse", "HEAD", cwd=TOOLKIT) if TOOLKIT.exists() else "",
        "toolkit_dirty_files": (git("status", "--porcelain", cwd=TOOLKIT).count("\n") + 1
                                if TOOLKIT.exists() and git("status", "--porcelain", cwd=TOOLKIT) else 0),
    }


def filter_env(env: dict) -> dict:
    """Keep only the variables that are safe to record (RECOMP_*, VH_*, XBOX_*)."""
    return {k: v for k, v in sorted(env.items()) if ENV_ALLOWED.match(k)}


def rel(path: Path) -> str:
    """Repo-relative, forward-slash path for manifests (no machine paths in evidence)."""
    try:
        return Path(path).resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return f"<outside-repo>/{Path(path).name}"
