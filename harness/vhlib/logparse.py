"""Deterministic log analysis: raw stderr log of GabrielRecomp -> facts (a plain dict).

Rules:
- Measures only what is in the log. Missing data stays None / empty ("unknown"), never a made-up 0
  that a check could mistake for healthy.
- Patterns come from the real emitters (src/main.c, src/recomp_manual.c, tools/xboxrecomp kernel/apu).
  If an emitter changes its format the detector goes silent, so every pattern has a fixture test in
  harness/tests/test_logparse.py and `facts["lines"]` lets callers notice an empty parse.
"""
from __future__ import annotations

import re
import statistics
from collections import Counter
from pathlib import Path

RE_FPS = re.compile(r"\[D3D11\] ([\d.]+) fps, (\d+) draws, (\d+) tris, (\d+) clears in ([\d.]+) s")
RE_FLIPS = re.compile(r"^\[GPU\] ([\d.]+) fps \((\d+) flips\)")
FROZEN_REPORTS = 2      # the toolkit reports every 10 s; one empty window can be a long load
RE_FPS_EXTRA_OFFSCR = re.compile(r"offscreen-last flips (\d+)")
RE_FPS_VSH_FAILED = re.compile(r"vsh \d+ \(progs \d+, failed (\d+)\)")
RE_FPS_SYNC = re.compile(
    r"\bclear \d+\.\d+ sync (\d+\.\d+)"
    r"(?: \| readback (\d+\.\d+) present (\d+\.\d+) busy flips (\d+)"
    r"(?: \| dxgi present (\d+\.\d+) calls (\d+))?)?(?= \||$)")
RE_GPU_NAME = re.compile(r"^\[D3D11\] GPU: (.+)")
RE_GPU_LOST = re.compile(r"^\[D3D11\] (Present failed 0x[0-9A-F]+, device 0x[0-9A-F]+.*)")
RE_D3D_VALIDATION = re.compile(r"^\[D3D11\] validation (\d+) x\d+ severity \d+: (.*)")
RE_CRASH = re.compile(r"^\[CRASH\] (.*)")
RE_BUGCHECK = re.compile(r"\*\*\* KeBugCheck(Ex)?: code=0x([0-9A-Fa-f]+)")
RE_BUGCHECK_EXIT = re.compile(r"^\[EXIT\] KeBugCheck(Ex)? 0x([0-9A-Fa-f]+)")
RE_ICALL_WILD = re.compile(r"\[ICALL\] target 0x([0-9A-Fa-f]+) is not code -- skipped (\d+) time")
RE_ICALL_FAIL = re.compile(r"\[ICALL\] Failed to resolve VA 0x([0-9A-Fa-f]+)")
RE_UNIMPL = re.compile(r"\[UNIMPL\] untranslated instruction REACHED: `(\w+)` at 0x([0-9A-Fa-f]+)")
RE_WATCHDOG = re.compile(r"^\[WATCHDOG\] no exit after (\d+)s")
RE_FILE_OPEN = re.compile(r"\[FILE\] (\S.*?) \(disp \d+ opts 0x[0-9A-Fa-f]+ from 0x[0-9A-Fa-f]+\) -> 0x([0-9A-Fa-f]{8})")
RE_FILE_FAIL = re.compile(r"\[FILE\] (\S.*?)\s+-> 0x([0-9A-Fa-f]{8}) FAILED")
RE_GPU_UNHANDLED = re.compile(r"\| (\d+) unhandled methods \((\d+) distinct\)")
RE_CONTIG_PEAK = re.compile(r"\[CONTIG\].* peak (\d+) KB")
RE_HITCH = re.compile(r"\[HITCH\] flip=(\d+) dt=([0-9.]+) ms \| in back end ([0-9.]+) \(draw ([0-9.]+) of which tex ([0-9.]+), clear ([0-9.]+), sync ([0-9.]+)\) \| outside ([0-9.-]+) \| draws (\d+), tex new (\d+) changed (\d+), vsh programs built \+(-?\d+)")
RE_SDL_UNDERRUN = re.compile(r"\[SDL2\] underrun x(\d+)")
RE_XA2_UNDERRUN = re.compile(r"\[XA2\].*underrun", re.I)
RE_AUDIO_STARVE = re.compile(r"\[AUDIO-HOST\].* starves=(\d+)")
RE_PAD = re.compile(r"PAD: .* at t=(\d+) ms|PAD: t=(\d+) ms")
RE_WINDOW_OPEN = re.compile(r"\[FBWIN\] framebuffer window open")
RE_WINDOW_CLOSED = re.compile(r"\[FBWIN\] window closed")
RE_SW_METHOD = re.compile(r"\[SWM\]")

# Longest context kept after a [CRASH] line (the emitter prints regs + guest stack right below it).
CRASH_CONTEXT_LINES = 12
# Cap per-key tables so a pathological log cannot make the facts file huge.
MAX_KEYS = 400


def _pct(sorted_vals: list[float], p: float) -> float:
    if not sorted_vals:
        raise ValueError("empty")
    k = (len(sorted_vals) - 1) * p
    lo, hi = int(k), min(int(k) + 1, len(sorted_vals) - 1)
    return sorted_vals[lo] + (sorted_vals[hi] - sorted_vals[lo]) * (k - lo)


def _norm_path(p: str) -> str:
    return p.strip().lower().replace("/", "\\")


def parse_text(lines, milestones: list[tuple[str, str]] | None = None) -> dict:
    """Parse an iterable of log lines (no trailing newline needed)."""
    ms_res = [(name, re.compile(rx)) for name, rx in (milestones or [])]
    ms_hit: dict[str, int] = {}

    f: dict = {
        "lines": 0,
        "window_opened": False,
        "window_closed": False,
        "fps_samples": [],          # [{line, t_end_s, fps, draws, window_s, offscreen_last, vsh_failed}]
        "crashes": [],              # [{line, kind, text, context}]
        "bugchecks": [],            # [{line, code, ex}]
        "wild_icalls": [],          # [{line, target, count}]
        "unimpl": {},               # "op@ADDR" -> hits
        "watchdog": None,           # seconds, if it fired
        "frozen": None,             # {line, flips, reports}: no new picture in that many 10 s reports, log still growing
        "file_opens": {},           # path -> successful opens
        "file_failures": {},        # "path -> 0xSTATUS" -> count
        "gpu": None,                # "name (vendor:device), driver, memory" as logged
        "d3d_validation": {},       # message id -> first text (VH_D3D_DEBUG=1)
        "gpu_unhandled": None,      # {methods, distinct} from the last report
        "contig_peak_kb": None,
        "underruns": {"sdl2": 0, "xa2_lines": 0, "host_starves": 0},
        "pad_last_ms": None,
        "hitches": [],              # [{line, dt_ms, inside_ms, tex_ms, sync_ms, outside_ms, tex_new, tex_changed, vsh_built}]
        "sw_methods": 0,
        "milestones": {},
    }
    opens: Counter = Counter()
    fails: Counter = Counter()
    unimpl: Counter = Counter()
    t_cum = 0.0
    pending_crash: dict | None = None
    still: dict | None = None

    for n, raw in enumerate(lines, 1):
        line = raw.rstrip("\r\n")
        f["lines"] = n

        if pending_crash is not None:
            if line.startswith("  ") and len(pending_crash["context"]) < CRASH_CONTEXT_LINES:
                pending_crash["context"].append(line.strip())
            else:
                pending_crash = None

        for name, rx in ms_res:
            if name not in ms_hit and rx.search(line):
                ms_hit[name] = n

        # Cheap prefilter: most lines are [GPU]/[KERNEL]/[TEXUSE] noise.
        if "[" not in line and "PAD:" not in line:
            continue

        m = RE_FLIPS.match(line)
        if m:
            if float(m.group(1)) or m.group(2) == "0":
                still = None
            else:
                still = still or {"line": n, "flips": int(m.group(2)), "reports": 0}
                still["reports"] += 1
                if still["reports"] >= max(FROZEN_REPORTS, (f["frozen"] or still)["reports"]):
                    f["frozen"] = dict(still)
            continue

        m = RE_FPS.search(line)
        if m:
            win = float(m.group(5))
            t_cum += win
            o = RE_FPS_EXTRA_OFFSCR.search(line)
            v = RE_FPS_VSH_FAILED.search(line)
            s = RE_FPS_SYNC.search(line)
            f["fps_samples"].append({
                "line": n, "t_end_s": round(t_cum, 1), "fps": float(m.group(1)),
                "draws": int(m.group(2)), "window_s": win,
                "offscreen_last": int(o.group(1)) if o else None,
                "vsh_failed": int(v.group(1)) if v else None,
                "sync_ms": float(s.group(1)) if s else None,
                "readback_ms": float(s.group(2)) if s and s.group(2) else None,
                "present_ms": float(s.group(3)) if s and s.group(3) else None,
                "busy_flips": int(s.group(4)) if s and s.group(4) else None,
                "dxgi_present_ms": float(s.group(5)) if s and s.group(5) else None,
                "dxgi_present_calls": int(s.group(6)) if s and s.group(6) else None,
            })
            continue
        m = RE_GPU_NAME.match(line)
        if m:
            f["gpu"] = m.group(1)
            continue
        m = RE_GPU_LOST.match(line)
        if m:                           # the picture is frozen from here on, whatever the fps lines say
            f["crashes"].append({"line": n, "kind": "gpu_lost", "text": m.group(1), "context": []})
            continue
        m = RE_D3D_VALIDATION.match(line)
        if m:
            f["d3d_validation"].setdefault(m.group(1), m.group(2))
            continue
        if RE_WINDOW_OPEN.search(line):
            f["window_opened"] = True
            continue
        if RE_WINDOW_CLOSED.search(line):
            f["window_closed"] = True
            continue
        m = RE_CRASH.match(line)
        if m:
            text = m.group(1)
            kind = ("stack_overflow" if "STACK OVERFLOW" in text
                    else "access_violation" if "Access violation" in text else "other")
            pending_crash = {"line": n, "kind": kind, "text": text, "context": []}
            f["crashes"].append(pending_crash)
            continue
        m = RE_BUGCHECK.search(line)
        if m:
            f["bugchecks"].append({"line": n, "code": f"0x{int(m.group(2), 16):08X}",
                                   "ex": bool(m.group(1))})
            continue
        m = RE_BUGCHECK_EXIT.match(line)
        if m:
            f["bugchecks"].append({"line": n, "code": f"0x{int(m.group(2), 16):08X}",
                                   "ex": bool(m.group(1)), "exit": True})
            continue
        m = RE_ICALL_WILD.search(line)
        if m:
            f["wild_icalls"].append({"line": n, "target": "0x" + m.group(1).upper(),
                                     "count": int(m.group(2))})
            continue
        m = RE_ICALL_FAIL.search(line)
        if m:
            f["wild_icalls"].append({"line": n, "target": "0x" + m.group(1).upper(), "count": 1,
                                     "unresolved": True})
            continue
        m = RE_UNIMPL.search(line)
        if m:
            unimpl[f"{m.group(1)}@{m.group(2).upper().rjust(8, '0')}"] += 1
            continue
        m = RE_WATCHDOG.match(line)
        if m:
            f["watchdog"] = int(m.group(1))
            continue
        m = RE_FILE_OPEN.search(line)
        if m:
            status = int(m.group(2), 16)
            key = _norm_path(m.group(1))
            if status < 0x80000000:
                opens[key] += 1
            else:
                fails[f"{key} -> 0x{status:08X}"] += 1
            continue
        m = RE_FILE_FAIL.search(line)
        if m:
            fails[f"{_norm_path(m.group(1))} -> 0x{int(m.group(2), 16):08X}"] += 1
            continue
        m = RE_GPU_UNHANDLED.search(line)
        if m:
            f["gpu_unhandled"] = {"methods": int(m.group(1)), "distinct": int(m.group(2))}
            continue
        m = RE_CONTIG_PEAK.search(line)
        if m:
            kb = int(m.group(1))
            f["contig_peak_kb"] = max(kb, f["contig_peak_kb"] or 0)
            continue
        m = RE_SDL_UNDERRUN.search(line)
        if m:
            f["underruns"]["sdl2"] = max(f["underruns"]["sdl2"], int(m.group(1)))
            continue
        m = RE_HITCH.search(line)
        if m:
            f["hitches"].append({"line": n, "dt_ms": float(m.group(2)), "inside_ms": float(m.group(3)),
                                 "tex_ms": float(m.group(5)), "sync_ms": float(m.group(7)), "outside_ms": float(m.group(8)),
                                 "tex_new": int(m.group(10)), "tex_changed": int(m.group(11)), "vsh_built": int(m.group(12))})
            continue
        if RE_XA2_UNDERRUN.search(line):
            f["underruns"]["xa2_lines"] += 1
            continue
        m = RE_AUDIO_STARVE.search(line)
        if m:
            f["underruns"]["host_starves"] = max(f["underruns"]["host_starves"], int(m.group(1)))
            continue
        m = RE_PAD.search(line)
        if m:
            f["pad_last_ms"] = int(m.group(1) or m.group(2))
            continue
        if RE_SW_METHOD.search(line):
            f["sw_methods"] += 1

    f["file_opens"] = dict(opens.most_common(MAX_KEYS))
    f["file_failures"] = dict(fails.most_common(MAX_KEYS))
    f["unimpl"] = dict(sorted(unimpl.items()))
    f["milestones"] = ms_hit
    f["fps"] = fps_summary(f["fps_samples"])
    return f


def fps_summary(samples: list[dict]) -> dict | None:
    """None when there are no samples: callers must treat that as 'cannot measure'."""
    vals = sorted(s["fps"] for s in samples)
    if not vals:
        return None
    return {
        "count": len(vals),
        "min": vals[0],
        "p10": round(_pct(vals, 0.10), 2),
        "median": round(statistics.median(vals), 2),
        "max": vals[-1],
        "last": samples[-1]["fps"],
        "covered_s": round(sum(s["window_s"] for s in samples), 1),
    }


def parse_file(path: Path, milestones: list[tuple[str, str]] | None = None) -> dict:
    path = Path(path)
    # latin-1 never fails on the byte soup these logs contain (the kernel prints raw bytes).
    with open(path, "r", encoding="latin-1", errors="replace", newline="") as fh:
        facts = parse_text((ln for ln in fh), milestones)
    facts["log_bytes"] = path.stat().st_size
    return facts


def stalls(samples: list[dict], below: float) -> list[dict]:
    """Contiguous runs of fps samples under `below`: [{from_s, to_s, min_fps}]."""
    out, cur = [], None
    prev_end = 0.0
    for s in samples:
        start = prev_end
        prev_end = s["t_end_s"]
        if s["fps"] < below:
            if cur is None:
                cur = {"from_s": round(start, 1), "to_s": s["t_end_s"], "min_fps": s["fps"]}
            else:
                cur["to_s"] = s["t_end_s"]
                cur["min_fps"] = min(cur["min_fps"], s["fps"])
        elif cur is not None:
            out.append(cur)
            cur = None
    if cur is not None:
        out.append(cur)
    return out
