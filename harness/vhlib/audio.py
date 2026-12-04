"""Per-channel click analysis of a 16-bit stereo WAV (the APU's own mix, RECOMP_AUDIO_WAV).

Why: "one ear is fine, the other crackles" is invisible to the log (no underrun, no starve) and to a level/dropout check.
A click here is an *isolated* sample that jumps away from both neighbours while the neighbours agree with each other
(x[i-1] ~ x[i+1]); that is how a stray sample looks, unlike a legitimately sharp waveform. The result is a lead, not a
verdict: a hard-panned noisy sound effect (rain, fire) looks the same, so a flagged stretch must be matched to a voice /
file (RECOMP_APU_VOICE_LOG, RECOMP_APU_SOLO) before anyone calls it a bug.
"""
from __future__ import annotations

import array
import sys
import wave
from pathlib import Path

DEFAULT_THR = 4000          # 16-bit units; a click must deviate this much from the mean of its neighbours
MIN_CLICKS_PER_S = 20       # a second counts as "crackling" on a channel from this many clicks
QUIET_MAX_PER_S = 2         # ... while the other channel has at most this many in the same second


def load_stereo16(path: str | Path) -> tuple[array.array, array.array, int]:
    with wave.open(str(path), "rb") as w:
        if w.getnchannels() != 2 or w.getsampwidth() != 2:
            raise ValueError(f"{path}: need 16-bit stereo, got {w.getnchannels()} ch x {w.getsampwidth() * 8} bit")
        fr = w.getframerate()
        raw = w.readframes(w.getnframes())
    a = array.array("h")
    a.frombytes(raw[: len(raw) // 4 * 4])
    if sys.byteorder == "big":
        a.byteswap()
    return a[0::2], a[1::2], fr


def click_indices(x, thr: int = DEFAULT_THR) -> list[int]:
    half = thr // 2
    out = []
    prev, cur = x[0], x[1] if len(x) > 1 else 0
    for i in range(1, len(x) - 1):
        nxt = x[i + 1]
        if abs(prev - nxt) < half and abs(cur - (prev + nxt) / 2) > thr:
            out.append(i)
        prev, cur = cur, nxt
    return out


def analyze(path: str | Path, thr: int = DEFAULT_THR) -> dict:
    left, right, fr = load_stereo16(path)
    dur = len(left) / fr
    res = {"file": str(path), "duration_s": round(dur, 1), "rate": fr, "thr": thr, "channels": {}, "asymmetric": []}
    per_sec = {}
    for name, ch in (("L", left), ("R", right)):
        idx = click_indices(ch, thr)
        secs: dict[int, int] = {}
        for i in idx:
            secs[i // fr] = secs.get(i // fr, 0) + 1
        per_sec[name] = secs
        res["channels"][name] = {"clicks": len(idx), "per_min": round(len(idx) / max(dur, 1e-9) * 60, 1),
                                 "seconds_with_clicks": len(secs)}
    for name, other in (("L", "R"), ("R", "L")):
        run = []
        for s in sorted(per_sec[name]):
            if per_sec[name][s] >= MIN_CLICKS_PER_S and per_sec[other].get(s, 0) <= QUIET_MAX_PER_S:
                if run and s == run[-1][1] + 1:
                    run[-1][1] = s
                    run[-1][2] += per_sec[name][s]
                else:
                    run.append([s, s, per_sec[name][s]])
        for a, b, n in run:
            res["asymmetric"].append({"channel": name, "from_s": a, "to_s": b + 1, "clicks": n})
    res["asymmetric"].sort(key=lambda r: r["from_s"])
    return res


def render(r: dict) -> str:
    L = [f"{r['file']}: {r['duration_s']} s @ {r['rate']} Hz, click threshold {r['thr']}"]
    for n in ("L", "R"):
        c = r["channels"][n]
        L.append(f"  {n}: {c['clicks']} isolated clicks ({c['per_min']}/min) in {c['seconds_with_clicks']} s")
    if r["asymmetric"]:
        L.append("  ONE-EAR crackle candidates (this channel noisy, the other clean in the same seconds):")
        for a in r["asymmetric"]:
            L.append(f"    {a['channel']}  {a['from_s']}s-{a['to_s']}s  {a['clicks']} clicks")
        L.append("  LEAD only: match the stretch to a voice/file (RECOMP_APU_VOICE_LOG / RECOMP_APU_SOLO) before calling it a bug;")
        L.append("  a hard-panned noisy effect looks the same.")
    else:
        L.append("  no one-ear crackle stretch")
    return "\n".join(L)
