"""Human/agent-readable renderings of runs, triage and comparisons (plain text/markdown)."""
from __future__ import annotations

from .logparse import stalls

ICON = {"PASS": "ok  ", "FAIL": "FAIL", "WARN": "warn", "BLOCKED": "BLKD", "NOT_REACHED": "miss"}


def _fps_line(f: dict) -> str:
    s = f.get("fps")
    if not s:
        return "fps: no samples"
    return (f"fps: median {s['median']}  p10 {s['p10']}  min {s['min']}  max {s['max']}  "
            f"({s['count']} samples, {s['covered_s']}s measured)")


def findings(facts: dict) -> list[str]:
    """Short lead lines an investigator reads first: what is notable in this log."""
    out = []
    if facts.get("crashes"):
        c = facts["crashes"][0]
        out.append(f"CRASH x{len(facts['crashes'])}: first at line {c['line']}: {c['text']}")
        for ctx in c["context"][:4]:
            out.append(f"    {ctx}")
    if facts.get("bugchecks"):
        by = {}
        for b in facts["bugchecks"]:
            by.setdefault(b["code"], []).append(b["line"])
        out.append("KeBugCheck: " + ", ".join(f"{k} x{len(v)} (line {v[0]})" for k, v in by.items()))
    if facts.get("wild_icalls"):
        t = sorted({w["target"] for w in facts["wild_icalls"]})
        out.append(f"wild indirect calls: {len(facts['wild_icalls'])} report(s), targets {', '.join(t[:6])} "
                   "-> a function pointer/global was overwritten (hunt the corruption, not the call site)")
    if facts.get("watchdog") is not None:
        out.append(f"WATCHDOG fired after {facts['watchdog']}s (hang)")
    if facts.get("frozen"):
        out.append(f"FROZEN picture: flip count stuck at {facts['frozen']['flips']} for {facts['frozen']['reports'] * 10}s or more "
                   f"from line {facts['frozen']['line']} while the log went on (hang)")
    dv = facts.get("d3d_validation") or {}
    if dv:
        out.append(f"D3D11 validation: {len(dv)} kind(s) of message, first: {next(iter(dv.values()))[:200]}")
    loops = sorted(((v, k) for k, v in facts.get("file_opens", {}).items() if v >= 200), reverse=True)[:4]
    for v, k in loops:
        out.append(f"file opened {v}x: {k}")
    fs = facts.get("fps_samples") or []
    for s in stalls(fs, 20)[:3]:
        out.append(f"fps under 20 from {s['from_s']}s to {s['to_s']}s (min {s['min_fps']})")
    if fs:
        slow = min(fs, key=lambda row: row["fps"])
        if slow["fps"] < 55 and slow.get("sync_ms") is not None:
            stat = (f"slowest sampled window: {slow['fps']:.1f} FPS (line {slow['line']}), "
                    f"sync {slow['sync_ms']:.2f} ms/flip")
            if slow.get("readback_ms") is not None:
                stat += (f"; readback {slow['readback_ms']:.2f}, present {slow['present_ms']:.2f} ms/flip, "
                         f"{slow['busy_flips']} busy flip(s)")
            if slow.get("dxgi_present_calls") and slow.get("dxgi_present_ms") is not None:
                stat += (f"; DXGI Present {slow['dxgi_present_ms']:.2f} ms/flip "
                         f"({slow['dxgi_present_calls']} calls)")
            out.append(stat)
    hs = facts.get("hitches") or []
    if hs:
        out_n = sum(1 for h in hs if h["outside_ms"] > 0.7 * h["dt_ms"])
        worst = max(hs, key=lambda h: h["dt_ms"])
        out.append(f"{len(hs)} frame hitch(es) over the limit, worst {worst['dt_ms']} ms (line {worst['line']}); "
                   f"{out_n} spent mostly OUTSIDE the renderer (executor/guest/IO), {len(hs) - out_n} inside it")
    if facts.get("underruns", {}).get("sdl2") or facts.get("underruns", {}).get("host_starves"):
        out.append(f"audio underruns: {facts['underruns']}")
    return out


def render_triage(facts: dict, results: list[dict], title: str) -> str:
    L = [f"# Triage: {title}", "",
         f"log lines: {facts['lines']}   window opened: {facts['window_opened']}   "
         f"window closed: {facts['window_closed']}", _fps_line(facts)]
    if facts.get("gpu"):
        L.append(f"GPU: {facts['gpu']}")
    if facts.get("gpu_unhandled"):
        L.append(f"NV2A unhandled methods: {facts['gpu_unhandled']['methods']} "
                 f"({facts['gpu_unhandled']['distinct']} distinct)")
    if facts.get("contig_peak_kb"):
        L.append(f"contiguous memory peak: {facts['contig_peak_kb']} KB")
    if facts.get("milestones"):
        L.append("milestones: " + ", ".join(f"{k}@line{v}" for k, v in facts["milestones"].items()))
    L.append("")
    lead = findings(facts)
    L.append("## Findings" if lead else "## Findings\n(none notable)")
    L += [f"- {x}" if not x.startswith("    ") else x for x in lead]
    L += ["", "## Checks"]
    for r in results:
        L.append(f"- [{ICON.get(r['state'], r['state'])}] {r['id']}: {r['detail']}")
    return "\n".join(L) + "\n"


def render_run_summary(manifest: dict, res: dict, facts: dict | None) -> str:
    g = manifest.get("git", {})
    L = [f"# Run {manifest['run_id']}", "",
         f"- verdict: **{res['verdict']}**   level: {manifest.get('level')}   scenario: {manifest['scenario']}   "
         f"profile: {manifest.get('profile')}",
         f"- ended by: {manifest.get('ended_by')} (exit {manifest.get('exit_code')}) after "
         f"{manifest.get('duration_s')}s of {manifest.get('planned_s')}s planned",
         f"- commit {str(g.get('commit'))[:10]} on {g.get('branch')}, tree dirty: {g.get('dirty')}; "
         f"toolkit {str(g.get('toolkit_commit'))[:10]} ({g.get('toolkit_dirty_files')} local edits)",
         f"- exe: {manifest.get('exe', {}).get('path')} stale vs sources: {manifest.get('exe', {}).get('stale')}",
         f"- visual verdict: {manifest.get('visual_verdict')} (a human must look at shots/)"]
    if manifest.get("blocked_reason"):
        L.append(f"- BLOCKED: {manifest['blocked_reason']}")
    L.append("")
    if facts is not None:
        L.append(render_triage(facts, res["checks"], manifest["run_id"]).split("\n", 2)[2])
    else:
        L += ["## Checks"] + [f"- [{ICON.get(r['state'], r['state'])}] {r['id']}: {r['detail']}" for r in res["checks"]]
    return "\n".join(L) + "\n"


def compare(a: dict, b: dict, name_a: str, name_b: str) -> str:
    """Side-by-side of two facts dicts: what moved between a (before) and b (after)."""
    def g(f, *path):
        cur = f
        for p in path:
            cur = cur.get(p) if isinstance(cur, dict) else None
            if cur is None:
                return None
        return cur
    rows = [
        ("fps median", g(a, "fps", "median"), g(b, "fps", "median")),
        ("fps p10", g(a, "fps", "p10"), g(b, "fps", "p10")),
        ("fps min", g(a, "fps", "min"), g(b, "fps", "min")),
        ("fps samples", g(a, "fps", "count"), g(b, "fps", "count")),
        ("crashes", len(a["crashes"]), len(b["crashes"])),
        ("bugchecks", len(a["bugchecks"]), len(b["bugchecks"])),
        ("wild icalls", len(a["wild_icalls"]), len(b["wild_icalls"])),
        ("distinct UNIMPL sites", len(a["unimpl"]), len(b["unimpl"])),
        ("max opens of one file", max(a["file_opens"].values(), default=0), max(b["file_opens"].values(), default=0)),
        ("failed-open kinds", len(a["file_failures"]), len(b["file_failures"])),
        ("NV2A distinct unhandled", g(a, "gpu_unhandled", "distinct"), g(b, "gpu_unhandled", "distinct")),
        ("audio underruns", sum(a["underruns"].values()), sum(b["underruns"].values())),
    ]
    L = [f"# Compare  A={name_a}  B={name_b}", "", f"{'metric':<26}{'A':>12}{'B':>12}  delta"]
    for label, x, y in rows:
        d = ""
        if isinstance(x, (int, float)) and isinstance(y, (int, float)):
            d = f"{y - x:+.2f}".rstrip("0").rstrip(".") if isinstance(x, float) or isinstance(y, float) else f"{y - x:+d}"
        L.append(f"{label:<26}{'-' if x is None else x!s:>12}{'-' if y is None else y!s:>12}  {d}")
    return "\n".join(L) + "\n"
