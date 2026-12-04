"""`vh.py status` and `vh.py logs`: read-only views of the working state."""
from __future__ import annotations

import json
import os
import re
import subprocess
import time
from pathlib import Path

from .common import ROOT, git, git_state, rel
from .runner import DEFAULT_EXE, IMAGE, exe_freshness, running_instances


def _fmt_t(ts: float) -> str:
    return time.strftime("%Y-%m-%d %H:%M", time.localtime(ts))


def instance_details() -> list[dict] | None:
    """Running GabrielRecomp processes with their parent pid (is it one of ours or the user's playtest?)."""
    pids = running_instances()
    if pids is None:
        return None
    if not pids:
        return []
    ps = ("Get-CimInstance Win32_Process -Filter \"Name='%s'\" | "
          "Select-Object ProcessId,ParentProcessId,CreationDate | ConvertTo-Json -Compress" % IMAGE)
    try:
        r = subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True, errors="replace", timeout=30)
        data = json.loads(r.stdout) if r.stdout.strip() else []
        return [data] if isinstance(data, dict) else data
    except (OSError, subprocess.SubprocessError, json.JSONDecodeError):
        return [{"ProcessId": p} for p in pids]


def pinned_toolkit_sha() -> str | None:
    p = ROOT / "tools" / "patches" / "README.md"
    if not p.exists():
        return None
    m = re.search(r"checkout ([0-9a-f]{40})", p.read_text(encoding="utf-8", errors="replace"))
    return m.group(1) if m else None


def status_text() -> str:
    g = git_state()
    exe = DEFAULT_EXE
    fr = exe_freshness(exe)
    L = ["# vanhelsing-recomp status", ""]
    L.append(f"branch {g['branch']}  commit {g['commit'][:10]}  tree dirty: {g['dirty']}")
    for fpath in g["dirty_files"][:12]:
        L.append(f"    {fpath}")
    pin = pinned_toolkit_sha()
    tk = g["toolkit_commit"]
    L.append(f"toolkit {tk[:10] or 'MISSING'} (pinned in tools/patches/README.md: {(pin or 'unknown')[:10]})"
             + ("" if not tk or not pin or tk == pin else "   <-- DIFFERENT from the pinned commit")
             + f"; {g['toolkit_dirty_files']} locally modified toolkit file(s) (patch applied/work in progress)")
    if not fr["exists"]:
        L.append(f"exe: MISSING {rel(exe)} (build: see AGENTS.md section 3)")
    else:
        L.append(f"exe: {rel(exe)}  {fr['size'] / 1e6:.1f} MB  built {_fmt_t(fr['mtime'])}")
        L.append(f"     newest source {fr['newest_source']} edited {_fmt_t(fr['newest_source_mtime'])}  ->  "
                 + ("STALE: rebuild before trusting a run" if fr["stale"] else "exe is up to date with src/"))
    L.append(f"game dump present: {(ROOT / 'game' / 'default.xbe').exists()}")
    inst = instance_details()
    if inst is None:
        L.append(f"{IMAGE}: UNKNOWN (cannot read the process table)")
    elif not inst:
        L.append(f"{IMAGE}: not running")
    else:
        for i in inst:
            L.append(f"{IMAGE}: running pid {i.get('ProcessId')} parent {i.get('ParentProcessId')}"
                     "  (harness runs refuse to start while it lives)")
    return "\n".join(L) + "\n"


def logs_report(limit: int = 12) -> str:
    """Inventory of logs/: size by kind, biggest items. Read-only; never deletes (see README for archiving)."""
    root = ROOT / "logs"
    if not root.exists():
        return "logs/ does not exist\n"
    total = 0
    by_ext: dict[str, list[int]] = {}
    big: list[tuple[int, str]] = []
    for dp, _dn, fns in os.walk(root):
        for fn in fns:
            p = Path(dp) / fn
            try:
                sz = p.stat().st_size
            except OSError:
                continue
            total += sz
            e = p.suffix.lower() or "(none)"
            by_ext.setdefault(e, [0, 0])
            by_ext[e][0] += 1
            by_ext[e][1] += sz
            big.append((sz, rel(p)))
    big.sort(reverse=True)
    L = [f"# logs/ inventory: {total / 1e9:.2f} GB", "", f"{'ext':<10}{'files':>8}{'MB':>10}"]
    for e, (n, sz) in sorted(by_ext.items(), key=lambda kv: -kv[1][1])[:10]:
        L.append(f"{e:<10}{n:>8}{sz / 1e6:>10.1f}")
    L += ["", f"largest {limit}:"] + [f"  {sz / 1e6:>9.1f} MB  {p}" for sz, p in big[:limit]]
    L += ["", "Read-only report. Keep: logs/save_backup_*, logs/keep/. Old numbered boots (bootNN.log), "
              "*.wav and frame dumps are the usual bulk; archive them by hand or with a task contract."]
    return "\n".join(L) + "\n"
