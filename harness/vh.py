#!/usr/bin/env python3
"""vh.py - bug-work harness for GabrielRecomp (Van Helsing, Xbox). Stdlib only. See harness/README.md.

    py -3 harness/vh.py status
    py -3 harness/vh.py triage logs/last-run.log [--save NAME]
    py -3 harness/vh.py run boot-menu
    py -3 harness/vh.py bug list | show VH-003 | verify VH-003
"""
from __future__ import annotations

import argparse
import json
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from vhlib import audio, bugs, checks, marks, report, runner, session, status  # noqa: E402
from vhlib.common import (PLAYTESTS, ROOT, RUNS, HarnessError, git_state, read_json, safe_id,  # noqa: E402
                          utc_now, write_json)
from vhlib.logparse import parse_file  # noqa: E402

EXIT = {"COMPLETED": 0, "COMPLETED_WITH_WARNINGS": 0, "FAILED": 2, "CANCELLED": 130}
AD_HOC_SKIP = {"survives_duration", "screenshot_not_black", "screenshot_edge_clean", "fps_regression", "exe_fresh"}


def _run_dir(arg: str) -> Path:
    """A run id (or unique prefix/suffix) -> its directory."""
    p = Path(arg)
    if p.is_dir() and (p / "result.json").exists():
        return p
    safe_id(arg, "run id")
    if (RUNS / arg).is_dir():
        return RUNS / arg
    hits = sorted(d for d in RUNS.glob(f"*{arg}*") if d.is_dir())
    if len(hits) == 1:
        return hits[0]
    raise HarnessError(f"run {arg!r}: {'no match' if not hits else 'ambiguous: ' + ', '.join(h.name for h in hits[:5])}")


def _facts_of(arg: str) -> tuple[dict, str]:
    """Run id, facts.json or raw log -> (facts, label)."""
    p = Path(arg)
    if p.is_file():
        if p.suffix == ".json":
            return read_json(p), p.name
        return parse_file(p), p.name
    d = _run_dir(arg)
    return read_json(d / "facts.json"), d.name


def cmd_status(_a):
    print(status.status_text(), end="")


def cmd_scenarios(_a):
    for name in runner.list_scenarios():
        s = runner.load_scenario(name)
        print(f"{name:<22} {s.get('duration_s'):>5}s  profile={s.get('profile', 'dev'):<8} {s.get('description', '')}")


def cmd_profiles(_a):
    for name, p in runner.load_profiles().items():
        print(f"{name:<10} {p.get('description', '')}")
        for k, v in p.get("env", {}).items():
            print(f"    {k}={v}")


def cmd_run(a):
    res = runner.run_scenario(a.scenario, profile=a.profile, exe=Path(a.exe) if a.exe else None, tag=a.tag,
                              duration=a.duration, shots=not a.no_shots)
    print((Path(res["dir"]) / "summary.md").read_text(encoding="utf-8"))
    print(f"evidence: {res['dir']}")
    if res["verdict"] == "BLOCKED":
        return 3
    expected = runner.load_scenario(a.scenario).get("expect_verdict")
    if expected:      # negative fixture: the *expected* verdict is the pass condition
        ok = res["verdict"] == expected
        print(f"NEGATIVE FIXTURE: expected {expected}, got {res['verdict']} -> "
              + ("harness caught it (OK)" if ok else "MISMATCH: the harness did not catch it"))
        return 0 if ok else 4
    return EXIT.get(res["verdict"], 3)


def cmd_triage(a):
    log = Path(a.log)
    if not log.is_file():
        raise HarnessError(f"log not found: {log}")
    ms, specs = None, list(checks.UNIVERSAL)
    if a.scenario:
        scn = runner.load_scenario(a.scenario)
        ms = [(m["name"], m["regex"]) for m in scn.get("milestone", [])]
        specs = [c for c in scn.get("check", []) if c["id"] not in AD_HOC_SKIP]
    facts = parse_file(log, ms)
    results = checks.evaluate(facts, specs, checks.Ctx())
    text = report.render_triage(facts, results, log.name)
    if a.json:
        print(json.dumps({"facts": facts, "checks": results}, indent=2))
        return 0
    print(text)
    if a.save:
        name = safe_id(a.save, "playtest name")
        d = PLAYTESTS / f"{utc_now().strftime('%y%m%d-%H%M%S')}-{name}"
        d.mkdir(parents=True)
        shutil.copy2(log, d / "run.log")        # logs/last-run.log is overwritten by the next launch
        write_json(d / "facts.json", facts)
        write_json(d / "result.json", {"verdict": checks.verdict(results), "checks": results,
                                       "git": git_state(), "source_log": log.name})
        (d / "triage.md").write_text(text, encoding="utf-8")
        print(f"saved playtest evidence: {d}")
    return 0


def cmd_runs(a):
    rows = []
    for d in sorted(RUNS.glob("*"), reverse=True)[: a.n]:
        try:
            r = read_json(d / "result.json")
            m = read_json(d / "run_manifest.json")
            rows.append(f"{d.name:<44} {r['verdict']:<24} {m.get('level')}  {m.get('duration_s')}s")
        except HarnessError:
            rows.append(f"{d.name:<44} NOT_VERIFIED (unreadable manifest)")
    print("\n".join(rows) or "no runs yet")


def cmd_report(a):
    print((_run_dir(a.run) / "summary.md").read_text(encoding="utf-8"))


def cmd_compare(a):
    fa, na = _facts_of(a.a)
    fb, nb = _facts_of(a.b)
    print(report.compare(fa, fb, na, nb))


def cmd_baseline(a):
    d = _run_dir(a.run)
    res, man, facts = read_json(d / "result.json"), read_json(d / "run_manifest.json"), read_json(d / "facts.json")
    if man.get("level") != "L2":
        raise HarnessError("baseline needs a real (L2) run")
    if res["verdict"] not in ("COMPLETED", "COMPLETED_WITH_WARNINGS"):
        raise HarnessError(f"run verdict {res['verdict']}: a baseline must come from a good run")
    if not facts.get("fps"):
        raise HarnessError("run has no fps samples")
    out = runner.BASELINES / f"{man['scenario']}.json"
    write_json(out, {"scenario": man["scenario"], "fps_median": facts["fps"]["median"], "fps_p10": facts["fps"]["p10"],
                     "run_id": man["run_id"], "commit": man["git"]["commit"], "dirty": man["git"]["dirty"],
                     "set_utc": utc_now().isoformat(timespec="seconds")})
    print(f"baseline written: {out.relative_to(ROOT)}  (median {facts['fps']['median']} fps)")


def cmd_bug(a):
    if a.sub == "list":
        rows = bugs.list_bugs()
        for b in rows:
            print(f"{b['id']}  {b['status']:<15} {b.get('area', ''):<7} {b['title']}")
        print(f"\n{len(rows)} bug(s); open/fix-unverified: "
              f"{sum(1 for b in rows if b['status'] in ('open', 'fix-unverified'))}")
    elif a.sub == "show":
        b = bugs.load_bug(a.id)
        for k in ("id", "title", "status", "area", "reported", "reported_by", "needs_human", "repro_scenario",
                  "repro_gap", "control_gap"):
            print(f"{k}: {b.get(k, '')}")
        print("symptom:", b.get("symptom", "").strip())
        print("hypothesis:", b.get("hypothesis", ""))
        print("evidence:", *b.get("evidence", []), sep="\n  - ")
        print("detectors:", json.dumps(bugs.detectors(b)))
        for h in b.get("history", []):
            print(f"history: {h['at']} {h['from']} -> {h['to']} run={h.get('run', '-')} {h.get('reason', '')}")
    elif a.sub == "new":
        p = bugs.new_bug(a.title, a.area, a.symptom or "(describe what happened)", a.by)
        print(f"created {p.relative_to(ROOT)}")
    elif a.sub == "verify":
        b = bugs.load_bug(a.id)
        if not b.get("repro_scenario"):
            raise HarnessError(f"{a.id} has no repro_scenario: {b.get('repro_gap') or 'add one before verifying'}")
        res = runner.run_scenario(b["repro_scenario"], profile=a.profile, exe=Path(a.exe) if a.exe else None,
                                  tag=a.tag or a.id.lower(),
                                  extra_checks=bugs.detectors(b), bug_id=a.id)
        print((Path(res["dir"]) / "summary.md").read_text(encoding="utf-8"))
        v = res["verdict"]
        run_id = res["run_id"]
        if v == "COMPLETED":
            print(f"{a.id}: detectors clean. If a fix was applied: "
                  f"py -3 harness/vh.py bug status {a.id} verified --run {run_id} --control <failed run id>")
        elif v == "FAILED":
            print(f"{a.id}: REPRODUCED (detector failed). evidence run {run_id}")
        else:
            print(f"{a.id}: INCONCLUSIVE ({v}). Not a pass; fix the blocker or milestone and re-run.")
        return EXIT.get(v, 3)
    elif a.sub == "status":
        bugs.set_status(a.id, a.status, _run_dir(a.run) if a.run else None, a.reason or "",
                        _run_dir(a.control) if a.control else None, a.no_control)
        print(f"{a.id} -> {a.status}")


def cmd_audio(a):
    print(audio.render(audio.analyze(a.wav, a.thr)))


def cmd_flicker_roi(a):
    from vhlib import flicker

    files = flicker.frames(Path(a.mark) / "f")
    if not files:
        raise HarnessError(f"no presented frame BMPs in {a.mark}")
    try:
        result = flicker.roi_contrast(files, tuple(a.region), tuple(a.control), a.threshold)
    except ImportError as e:
        raise HarnessError("flicker-roi needs Pillow") from e
    except (OSError, ValueError) as e:
        raise HarnessError(str(e)) from e
    if not result["pairs"]:
        raise HarnessError("no consecutive frame pairs in the mark")
    print(json.dumps(result, indent=2))


def _kv(items):
    out = {}
    for it in items or []:
        if "=" not in it:
            raise SystemExit(f"--set wants NAME=VALUE, got {it!r}")
        k, v = it.split("=", 1)
        out[k] = v
    return out


def cmd_mark(a):
    target, n = marks.mark(a.secs)
    print(f"mark saved: {n} frames in {target}")


def cmd_play(a):
    env = _kv(a.set)
    if a.res:
        env.setdefault("VH_RES", a.res)
    if a.aspect:
        env.setdefault("VH_ASPECT", a.aspect)
    # A 128 ms XAudio2 queue (default 43 ms) absorbs the APU front-end trap waits that left the speaker silent ~13-25 ms
    # every couple of seconds (VH-005: 74-87 holes per 194 s at 43 ms, 0-3 at 128 ms). Scenarios keep the default.
    env.setdefault("RECOMP_AUDIO_BUF_SAMPLES", "1024")
    env.setdefault("RECOMP_AUDIO_BUF_COUNT", "6")
    return session.play(a.save_as, seed=a.seed, profile=a.profile, extra_env=env)


def cmd_session(a):
    if a.sub == "start":
        st = session.start(a.name, seed=a.seed, profile=a.profile, exe=Path(a.exe) if a.exe else None,
                           extra_env=_kv(a.set))
        print(f"session {a.name} started, pid {st['pid']} (title-save directory under logs/harness/sessions/{a.name}/save)")
    elif a.sub == "press":
        print(f"queued {session.press(a.name, a.buttons)} press(es)")
    elif a.sub == "shot":
        print(session.shot(a.name))
    elif a.sub == "status":
        print(session.status(a.name))
    elif a.sub == "stop":
        print(session.stop(a.name, a.save_as))


def cmd_logs(_a):
    print(status.logs_report(), end="")


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(prog="vh.py", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status", help="git/toolkit/exe freshness and running instances").set_defaults(fn=cmd_status)
    sub.add_parser("scenarios", help="list scenarios").set_defaults(fn=cmd_scenarios)
    sub.add_parser("profiles", help="list env profiles").set_defaults(fn=cmd_profiles)
    r = sub.add_parser("run", help="run a scenario against the real exe and judge it")
    r.add_argument("scenario")
    r.add_argument("--profile")
    r.add_argument("--exe")
    r.add_argument("--tag")
    r.add_argument("--duration", type=float, help="override duration_s")
    r.add_argument("--no-shots", action="store_true")
    r.set_defaults(fn=cmd_run)
    t = sub.add_parser("triage", help="analyse any log (a playtest's last-run.log, an old bootNN.log)")
    t.add_argument("log")
    t.add_argument("--scenario", help="use this scenario's milestones and checks")
    t.add_argument("--save", metavar="NAME", help="keep a copy + facts under logs/harness/playtests/")
    t.add_argument("--json", action="store_true")
    t.set_defaults(fn=cmd_triage)
    n = sub.add_parser("runs", help="recent runs")
    n.add_argument("-n", type=int, default=10)
    n.set_defaults(fn=cmd_runs)
    rp = sub.add_parser("report", help="print a run's summary")
    rp.add_argument("run")
    rp.set_defaults(fn=cmd_report)
    c = sub.add_parser("compare", help="metrics of two runs/logs side by side (A=before, B=after)")
    c.add_argument("a")
    c.add_argument("b")
    c.set_defaults(fn=cmd_compare)
    b = sub.add_parser("baseline", help="set the fps baseline of a scenario from a good run")
    b.add_argument("action", choices=["set"])
    b.add_argument("run")
    b.set_defaults(fn=cmd_baseline)
    bg = sub.add_parser("bug", help="bug registry")
    bs = bg.add_subparsers(dest="sub", required=True)
    bs.add_parser("list")
    sh = bs.add_parser("show")
    sh.add_argument("id")
    nw = bs.add_parser("new")
    nw.add_argument("title")
    nw.add_argument("--area", default="other", choices=bugs.AREAS)
    nw.add_argument("--symptom", default="")
    nw.add_argument("--by", default="dev")
    vf = bs.add_parser("verify", help="run the bug's repro scenario with its detectors")
    vf.add_argument("id")
    vf.add_argument("--exe")
    vf.add_argument("--profile", help="override the scenario profile (control runs use nofix)")
    vf.add_argument("--tag", help="run id suffix (default: the bug id)")
    st = bs.add_parser("status", help="change status (verified/not-reproduced need a run as evidence)")
    st.add_argument("id")
    st.add_argument("status", choices=bugs.STATUSES)
    st.add_argument("--run")
    st.add_argument("--reason")
    st.add_argument("--control", help="run id of a FAILED run of the same scenario before the fix")
    st.add_argument("--no-control", action="store_true", help="no failing baseline exists (needs --reason)")
    bg.set_defaults(fn=cmd_bug)
    mk = sub.add_parser("mark", help="while playing: keep the last seconds of presented frames (flicker evidence)")
    mk.add_argument("--secs", type=float, default=3.0)
    mk.set_defaults(fn=cmd_mark)
    au = sub.add_parser("audio", help="per-channel click analysis of a stereo WAV (one-ear crackle)")
    au.add_argument("wav")
    au.add_argument("--thr", type=int, default=audio.DEFAULT_THR)
    au.set_defaults(fn=cmd_audio)
    fl = sub.add_parser("flicker-roi", help="measure local luma jumps against a control box in an F8 mark")
    fl.add_argument("mark", help="directory containing the presented frame BMPs")
    fl.add_argument("--region", nargs=4, type=int, required=True, metavar=("X0", "Y0", "X1", "Y1"))
    fl.add_argument("--control", nargs=4, type=int, required=True, metavar=("X0", "Y0", "X1", "Y1"))
    fl.add_argument("--threshold", type=float, default=8.0, help="luma levels of local contrast change")
    fl.set_defaults(fn=cmd_flicker_roi)
    pl = sub.add_parser("play", help="play by hand (currently blocked: partition isolation not established)")
    pl.add_argument("--seed", default="logs/save_backup_postboss", help="repo folder with a save to COPY (default: postboss)")
    pl.add_argument("--save-as", help="name of the save kept afterwards (save_backup_...)")
    pl.add_argument("--profile", default="dev")
    pl.add_argument("--aspect", choices=("fit", "stretch", "zoom", "blur"), help="how the 4:3 picture fills a wide window (VH_ASPECT): fit=black bars (default), blur=blurred sides, zoom=crop top/bottom, stretch=widen")
    pl.add_argument("--res", help="internal render resolution: 480p 720p 1080p 1440p 4k (VH_RES; whole scales of 480 lines, max 6x)")
    pl.add_argument("--set", action="append", metavar="NAME=VALUE", help="extra RECOMP_/VH_/XBOX_ variable (repeatable)")
    pl.set_defaults(fn=cmd_play)
    se = sub.add_parser("session", help="keep a real game alive and drive it by hand (to produce checkpoints)")
    ss = se.add_subparsers(dest="sub", required=True)
    s1 = ss.add_parser("start")
    s1.add_argument("name")
    s1.add_argument("--seed", help="repo folder holding a save to COPY into the session's own save dir")
    s1.add_argument("--profile", default="dev")
    s1.add_argument("--exe")
    s1.add_argument("--set", action="append", metavar="NAME=VALUE", help="extra RECOMP_/VH_/XBOX_ variable (repeatable)")
    s2 = ss.add_parser("press")
    s2.add_argument("name")
    s2.add_argument("buttons", nargs="+", help="e.g. a:200 lup:2000 start")
    for nm in ("shot", "status"):
        ss.add_parser(nm).add_argument("name")
    s3 = ss.add_parser("stop")
    s3.add_argument("name")
    s3.add_argument("--save-as", help="copy the session's save to logs/<save_backup_NAME>")
    se.set_defaults(fn=cmd_session)
    sub.add_parser("logs", help="inventory of logs/ (read-only)").set_defaults(fn=cmd_logs)
    return ap


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.fn(args) or 0
    except HarnessError as e:
        print(f"vh: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
