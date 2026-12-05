"""Marks: the player flags a moment ("the shadows are flickering NOW") and the harness keeps the frames the game presented around it.

How: a play session runs with VH_PRESENT_DUMP=<session>/dump/f. The exe writes every presented frame as a BMP only while that flag
file exists. `vh.py mark` (desktop shortcut "Van Helsing - Marcar piscada") creates the flag for a few seconds, removes it and moves
the frames into dump/markNN/. At the end of the session `report` measures each mark (vhlib.flicker) so a human report becomes numbers.

Cost: a mark of 3 s is ~180 BMPs (1x: 220 MB, 2x: 660 MB) and slows the game down while it records, so marks are short and rare.
"""
from __future__ import annotations

import os
import time
from pathlib import Path

from . import session
from .common import HarnessError, read_json


def newest_running() -> str:
    best = None
    if session.SESSIONS.is_dir():
        for d in session.SESSIONS.iterdir():
            sj = d / "session.json"
            if (d / "dump").is_dir() and sj.exists():
                st = read_json(sj)
                if session._alive_pid(st["pid"]) and (best is None or sj.stat().st_mtime > best[0]):
                    best = (sj.stat().st_mtime, st["name"])
    if not best:
        raise HarnessError("no running play session with frame dump (start the game with the 'Jogar' shortcut first)")
    return best[1]


def mark(secs: float = 3.0, name: str | None = None, sessions_dir: Path | None = None) -> tuple[Path, int]:
    name = name or newest_running()
    d = (sessions_dir or session.SESSIONS) / name / "dump"
    if not d.is_dir():
        raise HarnessError(f"session {name} has no dump folder (it was not started by `play`)")
    flag = d / "f"
    n_marks = len(list(d.glob("mark*")))
    flag.write_bytes(b"1")
    time.sleep(max(0.5, min(secs, 8.0)))
    flag.unlink()
    time.sleep(1.2)                                   # the last frame being written
    target = d / f"mark{n_marks + 1:02d}"
    target.mkdir()
    frames = sorted(d.glob("f_*.bmp"))
    for f in frames:
        os.replace(f, target / f.name)
    return target, len(frames)


def report(name: str, sessions_dir: Path | None = None) -> str:
    d = (sessions_dir or session.SESSIONS) / name / "dump"
    marks = sorted(d.glob("mark*")) if d.is_dir() else []
    if not marks:
        return "no marks recorded"
    from . import flicker
    out = [f"{len(marks)} mark(s) recorded in {d}"]
    for m in marks:
        fr = flicker.frames(m / "f")
        try:
            out.append(f"{m.name}: " + flicker.render(flicker.analyze(fr)).replace("\n", " | "))
        except ImportError:
            out.append(f"{m.name}: {len(fr)} frames (Pillow+numpy needed to measure)")
    return "\n".join(out)
