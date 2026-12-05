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
HF_WINDOW_S = 10            # high-frequency balance is measured over windows this long
HF_MIN = 3.0                # a window counts only if one side has at least this much hf (16-bit units, RMS of x[i]-x[i-1])
HF_RATIO_MAX = 1.5          # median louder/quieter hf ratio above this = one ear hisses (game sounds sit at 1.0-1.4)


def hf_balance(left, right, fr: int) -> dict:
    """High-frequency energy per channel (RMS of the sample-to-sample difference) per HF_WINDOW_S window.

    Why: the right-ear hiss of 2026-12-05 was not isolated clicks (0 found) but a low, constant 69 ms loop of hiss in one
    channel -- the LFE mixbin sent to the right by the even/odd mixdown. The clicks detector cannot see it; this can
    (right/left hf 1.5-36 before the fix, 0.97-1.4 after)."""
    n = len(left)
    w = max(1, int(fr * HF_WINDOW_S))
    out = []
    for s0 in range(0, n - w + 1, w):
        sl = sr = 0.0
        pl, pr = left[s0], right[s0]
        for i in range(s0 + 1, s0 + w):
            a, b = left[i], right[i]
            dl, dr = a - pl, b - pr
            sl += dl * dl
            sr += dr * dr
            pl, pr = a, b
        hl, hr = (sl / w) ** 0.5, (sr / w) ** 0.5
        out.append({"from_s": round(s0 / fr), "hf_L": round(hl, 1), "hf_R": round(hr, 1)})
    used = [x for x in out if max(x["hf_L"], x["hf_R"]) >= HF_MIN]
    ratios = sorted(max(x["hf_R"], 0.5) / max(x["hf_L"], 0.5) for x in used)
    med = ratios[len(ratios) // 2] if ratios else 1.0
    louder = "R" if med >= 1.0 else "L"
    sym = med if med >= 1.0 else 1.0 / med
    return {"windows": out, "used": len(used), "median_ratio_R_over_L": round(med, 2),
            "louder": louder, "imbalance": round(sym, 2)}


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
    res["hf"] = hf_balance(left, right, fr)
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
    h = r.get("hf")
    if h:
        L.append(f"  high-frequency balance: median R/L {h['median_ratio_R_over_L']} over {h['used']} windows of {HF_WINDOW_S} s"
                 f" ({'ONE-EAR HISS on ' + h['louder'] if h['imbalance'] > HF_RATIO_MAX else 'balanced'})")
    return "\n".join(L)
