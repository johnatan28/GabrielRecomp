"""Acceptance checks: facts + run context -> verdict. Deterministic, no LLM.

Check states:
  PASS         measured and within the spec
  FAIL         measured and outside the spec
  WARN         measured, outside a soft spec (never fails the run)
  BLOCKED      could not measure (missing data). Unknown is never healthy.
  NOT_REACHED  a milestone the scenario expected did not happen (run is PARTIAL, not failed)

Run verdict precedence (harness-engineering): CANCELLED > FAILED > BLOCKED > PARTIAL >
NOT_VERIFIED (no checks) > COMPLETED_WITH_WARNINGS > COMPLETED.
The producer (the game under test) never grades itself: every check re-reads the log/PNGs from disk.
"""
from __future__ import annotations

from pathlib import Path

from .logparse import stalls

PASS, FAIL, WARN, BLOCKED, NOT_REACHED = "PASS", "FAIL", "WARN", "BLOCKED", "NOT_REACHED"

# Benign, known untranslated sites: the cli/sti pair of one USB driver routine (XBE section XPP), which reads the OHCI frame number and the
# APU sample counter with interrupts off (see context/00-project-context.md). The same 275 bytes sit 0x380 further on in the EU/AU executable.
DEFAULT_KNOWN_UNIMPL = ["cli@00207A68", "sti@00207A79", "cli@00207DE8", "sti@00207DF9"]
# Failed opens a fresh save profile always produces (title looks for state that does not exist yet).
DEFAULT_KNOWN_FAILED_OPEN = ["contentmeta.xbx", "statcarry.dat", "savemeta.xbx", "userdata.sdb"]


class Ctx:
    """What a check may know besides the log: how the process ended, screenshots, baseline."""

    def __init__(self, ended_by: str | None = None, exit_code: int | None = None,
                 duration_s: float | None = None, planned_s: float | None = None,
                 screenshots: list[Path] | None = None, baseline: dict | None = None,
                 exe_stale: bool | None = None, audio: dict | None = None):
        self.ended_by = ended_by          # "duration" | "exit" | "stalled" | "timeout" | None (ad-hoc log)
        self.exit_code = exit_code
        self.duration_s = duration_s
        self.planned_s = planned_s
        self.screenshots = screenshots or []
        self.baseline = baseline
        self.audio = audio                # vhlib.audio.analyze() of the run's WAV, when the scenario captured one
        self.exe_stale = exe_stale


def _r(state: str, detail: str, **data) -> dict:
    return {"state": state, "detail": detail, **({"data": data} if data else {})}


# --- individual checks ---------------------------------------------------------------------------

def c_no_crash(f, p, ctx):
    if not f["lines"]:
        return _r(BLOCKED, "log is empty: nothing measured")
    if f["crashes"]:
        c = f["crashes"][0]
        return _r(FAIL, f"{len(f['crashes'])} crash block(s); first at line {c['line']}: {c['text']}",
                  first=c)
    return _r(PASS, "no [CRASH] block in the log")


def c_no_bugcheck(f, p, ctx):
    allow = {int(x, 16) if isinstance(x, str) else int(x) for x in p.get("allow", [])}
    bad = [b for b in f["bugchecks"] if int(b["code"], 16) not in allow]
    if bad:
        codes = sorted({b["code"] for b in bad})
        return _r(FAIL, f"{len(bad)} KeBugCheck call(s), codes {', '.join(codes)}; first at line {bad[0]['line']}",
                  bugchecks=bad[:10])
    return _r(PASS, "no KeBugCheck")


def c_no_wild_icall(f, p, ctx):
    mx = int(p.get("max", 0))
    n = len(f["wild_icalls"])
    if n > mx:
        targets = sorted({w["target"] for w in f["wild_icalls"]})
        return _r(FAIL, f"{n} wild indirect call report(s) (targets {', '.join(targets[:6])}); "
                        f"first at line {f['wild_icalls'][0]['line']}: a global/function pointer was overwritten",
                  targets=targets)
    return _r(PASS, f"{n} wild indirect calls (limit {mx})")


def c_no_hang(f, p, ctx):
    if f["watchdog"] is not None:
        return _r(FAIL, f"[WATCHDOG] fired after {f['watchdog']}s")
    if ctx.ended_by == "stalled":
        return _r(FAIL, "log stopped growing (process alive but silent): hang")
    if f["frozen"]:
        z = f["frozen"]
        return _r(FAIL, f"no new picture for {z['reports'] * 10}s or more from line {z['line']} "
                        f"(flip count stuck at {z['flips']}, log still growing): hang")
    return _r(PASS, "no watchdog, no stalled log, no frozen picture")


def c_survives_duration(f, p, ctx):
    if ctx.ended_by is None:
        return _r(BLOCKED, "ad-hoc log: process lifetime unknown")
    if ctx.ended_by == "duration":
        return _r(PASS, f"process still running when the harness stopped it at {ctx.planned_s}s")
    if ctx.ended_by == "exit":
        return _r(FAIL, f"process exited by itself with code {ctx.exit_code} after "
                        f"{ctx.duration_s:.0f}s of {ctx.planned_s}s planned")
    return _r(FAIL, f"process ended abnormally ({ctx.ended_by})")


def c_window_opened(f, p, ctx):
    if not f["lines"]:
        return _r(BLOCKED, "log is empty")
    return _r(PASS, "framebuffer window opened") if f["window_opened"] else _r(FAIL, "framebuffer window never opened")


def _need_fps(f):
    return f["fps"] is None


def c_fps_median_min(f, p, ctx):
    if _need_fps(f):
        return _r(BLOCKED, "no [D3D11] fps samples in the log: cannot measure")
    need, got = float(p["value"]), f["fps"]["median"]
    return _r(PASS if got >= need else FAIL, f"median fps {got} (need >= {need}, {f['fps']['count']} samples)",
              median=got)


def c_fps_p10_min(f, p, ctx):
    if _need_fps(f):
        return _r(BLOCKED, "no [D3D11] fps samples in the log: cannot measure")
    need, got = float(p["value"]), f["fps"]["p10"]
    return _r(PASS if got >= need else FAIL, f"p10 fps {got} (need >= {need})", p10=got)


def c_fps_no_stall(f, p, ctx):
    """No stretch of the run below `below` fps for `min_seconds` or more (the 'stutter after the boss')."""
    if _need_fps(f):
        return _r(BLOCKED, "no [D3D11] fps samples in the log: cannot measure")
    below, mins = float(p.get("below", 20)), float(p.get("min_seconds", 20))
    bad = [s for s in stalls(f["fps_samples"], below) if s["to_s"] - s["from_s"] >= mins]
    if bad:
        return _r(FAIL, f"fps < {below} for >= {mins}s: " + "; ".join(
            f"{s['from_s']}-{s['to_s']}s (min {s['min_fps']})" for s in bad[:4]), stalls=bad)
    return _r(PASS, f"no stretch under {below} fps lasting {mins}s")


def c_no_offscreen_present(f, p, ctx):
    """The window must always show a screen-sized target; `offscreen-last flips` counts the times the last
    drawn target was a smaller (shadow-map/reflection) pass instead (src/gpu/d3d11_backend.c)."""
    vals = [s["offscreen_last"] for s in f["fps_samples"] if s.get("offscreen_last") is not None]
    if not vals:
        return _r(BLOCKED, "no 'offscreen-last flips' counter in the fps lines (older exe?): cannot measure")
    worst = max(vals)
    return _r(PASS if worst == 0 else FAIL, f"offscreen-last flips max {worst} over {len(vals)} samples")


def c_min_fps_samples(f, p, ctx):
    n = f["fps"]["count"] if f["fps"] else 0
    need = int(p["value"])
    return _r(PASS if n >= need else FAIL, f"{n} fps samples (need >= {need}): the renderer "
              "must have produced frames for long enough to measure")


def c_max_opens_per_file(f, p, ctx):
    """A file opened thousands of times = a subsystem retrying a start (xmu0_6.xib after Hyde: 2236 opens)."""
    limit = int(p["value"])
    ignore = [s.lower() for s in p.get("ignore", [])]
    over = {k: v for k, v in f["file_opens"].items()
            if v > limit and not any(i in k for i in ignore)}
    if over:
        top = sorted(over.items(), key=lambda kv: -kv[1])[:5]
        return _r(FAIL, f"open loop: " + ", ".join(f"{k} x{v}" for k, v in top) + f" (limit {limit})",
                  over=dict(top))
    return _r(PASS, f"no file opened more than {limit} times")


def c_unimpl_known(f, p, ctx):
    known = set(p.get("known", DEFAULT_KNOWN_UNIMPL))
    new = {k: v for k, v in f["unimpl"].items() if k not in known}
    if new:
        return _r(FAIL, "untranslated instruction reached at unknown site(s): " +
                  ", ".join(f"{k} x{v}" for k, v in list(new.items())[:6]), new=new)
    return _r(PASS, f"only known UNIMPL sites ({len(f['unimpl'])} distinct)")


def c_failed_opens_known(f, p, ctx):
    known = [s.lower() for s in p.get("known", DEFAULT_KNOWN_FAILED_OPEN)]
    new = {k: v for k, v in f["file_failures"].items() if not any(s in k for s in known)}
    sev = FAIL if p.get("severity") == "fail" else WARN
    if new:
        top = list(new.items())[:5]
        return _r(sev, "failed file opens outside the known set: " + ", ".join(f"{k} x{v}" for k, v in top),
                  new=dict(top))
    return _r(PASS, "failed opens are all in the known set")


def c_max_underruns(f, p, ctx):
    u = f["underruns"]
    total = u["sdl2"] + u["host_starves"]
    lim = int(p.get("value", 0))
    sev = FAIL if p.get("severity") == "fail" else WARN
    return _r(PASS if total <= lim else sev, f"audio underruns/starves {total} (limit {lim}); "
              f"xa2 underrun lines {u['xa2_lines']}")


def c_gpu_unhandled_max(f, p, ctx):
    g = f["gpu_unhandled"]
    if g is None:
        return _r(BLOCKED, "no '[GPU] ... unhandled methods' report in the log")
    lim = int(p["value"])
    return _r(PASS if g["distinct"] <= lim else FAIL, f"{g['distinct']} distinct unhandled NV2A methods (limit {lim})")


def c_milestone(f, p, ctx):
    name = p["name"]
    hit = f["milestones"].get(name)
    if hit:
        return _r(PASS, f"milestone '{name}' reached at log line {hit}")
    return _r(NOT_REACHED, f"milestone '{name}' never reached (run is PARTIAL, not a pass)")


def c_screenshot_not_black(f, p, ctx):
    if not ctx.screenshots:
        return _r(BLOCKED, "no screenshots captured")
    try:
        from PIL import Image, ImageStat
    except ImportError:
        return _r(BLOCKED, "Pillow is not installed")
    floor = float(p.get("min_mean", 6.0))
    means = []
    for png in ctx.screenshots:
        with Image.open(png) as im:
            means.append((Path(png).name, round(sum(ImageStat.Stat(im.convert("RGB")).mean) / 3, 2)))
    black = [n for n, m in means if m < floor]
    best = max(m for _, m in means)
    if black and len(black) == len(means):
        return _r(FAIL, f"every screenshot is black (mean < {floor}): {means}", means=means)
    if black:
        return _r(WARN, f"{len(black)}/{len(means)} screenshots black (best mean {best})", means=means)
    return _r(PASS, f"{len(means)} screenshots, mean brightness {min(m for _, m in means)}..{best}", means=means)


def c_audio_one_ear(f, p, ctx):
    """No stretch where one channel of the APU's final mix is noisy (isolated clicks) while the other is clean."""
    if ctx.audio is None:
        return _r(BLOCKED, "no WAV captured (profile audio + RECOMP_AUDIO_WAV={run}/audio.wav)")
    bad = ctx.audio["asymmetric"]
    if bad:
        txt = ", ".join(f"{a['channel']} {a['from_s']}-{a['to_s']}s ({a['clicks']} clicks)" for a in bad[:4])
        return _r(FAIL, f"one-ear crackle candidates: {txt}", stretches=bad)
    c = ctx.audio["channels"]
    return _r(PASS, f"no one-ear crackle in {ctx.audio['duration_s']} s of audio (clicks L {c['L']['clicks']}, R {c['R']['clicks']})")


def c_audio_hf_balance(f, p, ctx):
    """One ear hissing all the time: median high-frequency ratio between channels (vhlib.audio.hf_balance) under
    `value` (default 1.5). Caught the LFE bin sent to the right ear only (R/L 2.5 median) that the click check missed."""
    if ctx.audio is None:
        return _r(BLOCKED, "no WAV captured (profile audio + RECOMP_AUDIO_WAV={run}/audio.wav)")
    h = ctx.audio.get("hf")
    if not h or not h["used"]:
        return _r(BLOCKED, "no window with enough high-frequency signal to compare")
    lim = float(p.get("value", 1.5))
    msg = f"median R/L high-frequency ratio {h['median_ratio_R_over_L']} over {h['used']} windows (limit {lim})"
    if h["imbalance"] > lim:
        return _r(FAIL, f"one-ear hiss on {h['louder']}: " + msg, windows=h["windows"])
    return _r(PASS, msg)


def c_screenshot_black_floor(f, p, ctx):
    """Broken shadows paint big pure-black areas on the ground (internal scale > 1 once did: 35% of the lower part of the frame,
    against ~0.1% when healthy). Looks only at shots taken from `from_s` seconds on (earlier ones are menus/loading) and
    only at the band y0..y1 of the frame (default 50-72%).

    ONLY RELIABLE ON A STILL SCENE (no random input): on a monkey run a fade-in, a dialogue box or the death screen are also big
    black areas and gave false FAILs (measured: healthy runs up to 58%). On a fixed spot healthy is <=1.3% and the broken 2x is
    18-45%, so use agg = "median" over several shots (one fade cannot decide it)."""
    if not ctx.screenshots:
        return _r(BLOCKED, "no screenshots captured")
    try:
        from PIL import Image
    except ImportError:
        return _r(BLOCKED, "Pillow is not installed")
    import re as _re
    start, cap, lum = float(p.get("from_s", 0)), float(p.get("max_pct", 5.0)), int(p.get("black_below", 6))
    vals = []
    for png in ctx.screenshots:
        m = _re.match(r"t(\d+)\.png$", Path(png).name)
        if m and int(m.group(1)) < start:
            continue
        with Image.open(png) as im:
            g = im.convert("L")
            w, h = g.size
            low = g.crop((0, int(h * float(p.get("y0", 0.50))), w, int(h * float(p.get("y1", 0.72))))).histogram()
            vals.append((Path(png).name, round(100.0 * sum(low[:lum]) / max(1, sum(low)), 1)))
    if not vals:
        return _r(BLOCKED, f"no screenshot taken at or after {start:.0f}s")
    pcts = sorted(v for _, v in vals)
    agg = p.get("agg", "max")
    worst = pcts[len(pcts) // 2] if agg == "median" else pcts[-1]
    if worst > cap:
        return _r(FAIL, f"near-black ground {agg} {worst}% of the band (limit {cap}%): {vals}", values=vals)
    return _r(PASS, f"near-black ground {agg} {worst}% over {len(vals)} shots (limit {cap}%)", values=vals)


def c_screenshot_edge_clean(f, p, ctx):
    """Frame-edge line bug: the outermost column/row must resemble the one next to it (not a stale 1-px line)."""
    if not ctx.screenshots:
        return _r(BLOCKED, "no screenshots captured")
    try:
        from PIL import Image, ImageChops, ImageStat
    except ImportError:
        return _r(BLOCKED, "Pillow is not installed")
    tol = float(p.get("max_mean_diff", 40.0))

    def mdiff(a, b):
        return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3

    worst = []
    for png in ctx.screenshots:
        with Image.open(png) as im:
            im = im.convert("RGB")
            w, h = im.size
            if w < 8 or h < 8:
                continue
            d = max(mdiff(im.crop((0, 0, 1, h)), im.crop((1, 0, 2, h))),
                    mdiff(im.crop((w - 1, 0, w, h)), im.crop((w - 2, 0, w - 1, h))),
                    mdiff(im.crop((0, 0, w, 1)), im.crop((0, 1, w, 2))),
                    mdiff(im.crop((0, h - 1, w, h)), im.crop((0, h - 2, w, h - 1))))
            worst.append((Path(png).name, round(d, 1)))
    if not worst:
        return _r(BLOCKED, "screenshots too small to measure")
    bad = [(n, d) for n, d in worst if d > tol]
    if bad:
        return _r(FAIL, f"edge row/column differs from its neighbour by more than {tol}: {bad[:3]}", worst=worst)
    return _r(PASS, f"edges consistent with neighbours (worst {max(d for _, d in worst)})")


def c_fps_regression(f, p, ctx):
    """Median fps must not fall more than max_drop_pct below the committed baseline for this scenario."""
    if ctx.baseline is None:
        return _r(BLOCKED, "no baseline for this scenario (run `vh.py baseline set <run>` after a good run)")
    if _need_fps(f):
        return _r(BLOCKED, "no fps samples: cannot compare to baseline")
    base, got = float(ctx.baseline["fps_median"]), f["fps"]["median"]
    drop = float(p.get("max_drop_pct", 10.0))
    floor = base * (1 - drop / 100.0)
    return _r(PASS if got >= floor else FAIL,
              f"median fps {got} vs baseline {base} (floor {floor:.1f}, -{drop}%)", baseline=base, got=got)


def c_exe_fresh(f, p, ctx):
    if ctx.exe_stale is None:
        return _r(BLOCKED, "exe freshness unknown (ad-hoc log)")
    return _r(WARN, "exe is older than its sources: this run may not reflect the current tree") if ctx.exe_stale \
        else _r(PASS, "exe is newer than every source file")


CHECKS = {
    "no_crash": c_no_crash,
    "no_bugcheck": c_no_bugcheck,
    "no_wild_icall": c_no_wild_icall,
    "no_hang": c_no_hang,
    "survives_duration": c_survives_duration,
    "window_opened": c_window_opened,
    "fps_median_min": c_fps_median_min,
    "fps_p10_min": c_fps_p10_min,
    "fps_no_stall": c_fps_no_stall,
    "min_fps_samples": c_min_fps_samples,
    "no_offscreen_present": c_no_offscreen_present,
    "max_opens_per_file": c_max_opens_per_file,
    "unimpl_known": c_unimpl_known,
    "failed_opens_known": c_failed_opens_known,
    "max_underruns": c_max_underruns,
    "gpu_unhandled_max": c_gpu_unhandled_max,
    "milestone": c_milestone,
    "screenshot_not_black": c_screenshot_not_black,
    "screenshot_black_floor": c_screenshot_black_floor,
    "audio_one_ear": c_audio_one_ear,
    "audio_hf_balance": c_audio_hf_balance,
    "screenshot_edge_clean": c_screenshot_edge_clean,
    "fps_regression": c_fps_regression,
    "exe_fresh": c_exe_fresh,
}

# Applied to every ad-hoc triage (`vh.py triage <log>`): the universal "is this log healthy" set.
UNIVERSAL = [
    {"id": "no_crash"}, {"id": "no_bugcheck"}, {"id": "no_wild_icall"}, {"id": "no_hang"},
    {"id": "window_opened"}, {"id": "unimpl_known"}, {"id": "failed_opens_known"},
    {"id": "max_opens_per_file", "value": 400,
     "ignore": ["\\device\\harddisk0", "t:\\", "u:\\"]},
]


def validate_specs(specs: list[dict]) -> list[str]:
    """Contract validation: report every problem at once."""
    errs = []
    for i, s in enumerate(specs):
        cid = s.get("id")
        if cid not in CHECKS:
            errs.append(f"check #{i}: unknown id {cid!r} (known: {', '.join(sorted(CHECKS))})")
            continue
        if cid in {"fps_median_min", "fps_p10_min", "max_opens_per_file", "min_fps_samples",
                   "gpu_unhandled_max"} and "value" not in s:
            errs.append(f"check #{i} {cid}: missing 'value'")
        if cid == "milestone" and "name" not in s:
            errs.append(f"check #{i} milestone: missing 'name'")
    return errs


def evaluate(facts: dict, specs: list[dict], ctx: Ctx | None = None) -> list[dict]:
    ctx = ctx or Ctx()
    out = []
    for s in specs:
        params = {k: v for k, v in s.items() if k != "id"}
        try:
            res = CHECKS[s["id"]](facts, params, ctx)
        except Exception as e:  # a broken check must not look like a pass
            res = _r(BLOCKED, f"check raised {type(e).__name__}: {e}")
        label = s["id"] + (f":{s['name']}" if s["id"] == "milestone" else "")
        out.append({"id": label, **res})
    return out


def verdict(results: list[dict], cancelled: bool = False) -> str:
    if cancelled:
        return "CANCELLED"
    states = {r["state"] for r in results}
    if FAIL in states:
        return "FAILED"
    if BLOCKED in states:
        return "BLOCKED"
    if NOT_REACHED in states:
        return "PARTIAL"
    if not results:
        return "NOT_VERIFIED"
    if WARN in states:
        return "COMPLETED_WITH_WARNINGS"
    return "COMPLETED"
