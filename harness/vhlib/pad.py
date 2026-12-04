"""Scripted pad input for RECOMP_PAD_SCRIPT (toolkit src/usb/usb_gamepad.c):

    <ms>:<button>[+<button>...][:<hold ms>]   entries separated by commas or newlines, <= 256 entries.
    Times count from the first pad report the title asks for (enumeration), not from process start.

`monkey_script` generates deterministic pseudo-random play (the "monkey test" that ran 4 minutes without a
crash in the notes) from a seed, so the same scenario sends the same inputs on every machine.
Pause/menu buttons are never generated: a stray Start would pause the game for the rest of the run
(it did, in the first continue-save attempt).
"""
from __future__ import annotations

import random
import re

MAX_ENTRIES = 256
KNOWN = {"up", "down", "left", "right", "start", "back", "lthumb", "rthumb", "a", "b", "x", "y", "black", "white",
         "lt", "rt", "lleft", "lright", "lup", "ldown", "rleft", "rright", "rup", "rdown"}
NEVER_RANDOM = {"start", "back", "black", "white", "lthumb", "rthumb"}
# (button, weight, hold_ms range). Movement is long holds, attacks are taps.
MONKEY = [("lup", 5, (1200, 2800)), ("lleft", 2, (400, 1000)), ("lright", 2, (400, 1000)), ("ldown", 1, (400, 900)),
          ("a", 3, (120, 200)), ("x", 3, (120, 200)), ("y", 1, (120, 200)), ("b", 1, (120, 200)),
          ("rt", 1, (120, 300)), ("lt", 1, (120, 300))]
ENTRY = re.compile(r"^(\d+):([a-z]+(?:\+[a-z]+)*)(?::(\d+))?$")


def parse(spec: str) -> list[tuple[int, list[str], int | None]]:
    out = []
    for raw in re.split(r"[,\n]", spec):
        raw = raw.strip()
        if not raw:
            continue
        m = ENTRY.match(raw)
        if not m:
            raise ValueError(f"bad pad entry {raw!r} (want <ms>:<button>[+<button>][:<hold ms>])")
        buttons = m.group(2).split("+")
        bad = [b for b in buttons if b not in KNOWN]
        if bad:
            raise ValueError(f"unknown button(s) {bad} in {raw!r}")
        out.append((int(m.group(1)), buttons, int(m.group(3)) if m.group(3) else None))
    return out


def monkey_script(seed: int, from_s: float, to_s: float, step_ms: int = 700) -> list[str]:
    rng = random.Random(seed)
    names = [m[0] for m in MONKEY]
    weights = [m[1] for m in MONKEY]
    rng_by = {m[0]: m[2] for m in MONKEY}
    t = int(from_s * 1000)
    end = int(to_s * 1000)
    out = []
    while t < end and len(out) < MAX_ENTRIES:
        b = rng.choices(names, weights)[0]
        lo, hi = rng_by[b]
        out.append(f"{t}:{b}:{rng.randint(lo, hi)}")
        t += step_ms + rng.randint(0, step_ms // 2)
    return out


def build(scn: dict) -> str | None:
    """Full RECOMP_PAD_SCRIPT text for a scenario (explicit `pad` entries + optional `pad_monkey`), or None."""
    entries = [e.strip() for e in re.split(r"[,\n]", scn.get("pad", "")) if e.strip()]
    mk = scn.get("pad_monkey")
    if mk:
        entries += monkey_script(int(mk["seed"]), float(mk["from_s"]), float(mk["to_s"]), int(mk.get("step_ms", 700)))
    return "\n".join(entries) if entries else None


def validate(scn: dict) -> list[str]:
    errs = []
    try:
        parse(scn.get("pad", ""))
    except ValueError as e:
        return [str(e)]
    mk = scn.get("pad_monkey")
    if mk:
        for k in ("seed", "from_s", "to_s"):
            if k not in mk:
                errs.append(f"pad_monkey needs {k}")
        if not errs:
            if not 0 <= float(mk["from_s"]) < float(mk["to_s"]):
                errs.append("pad_monkey needs 0 <= from_s < to_s")
            if float(mk["to_s"]) > float(scn.get("duration_s", 0)) + 30:
                errs.append("pad_monkey.to_s is far beyond duration_s")
    if not errs:
        try:
            total = len(parse(build(scn) or ""))
        except ValueError as e:
            return [str(e)]
        if total > MAX_ENTRIES:
            errs.append(f"{total} pad entries > {MAX_ENTRIES} (toolkit limit)")
    return errs
