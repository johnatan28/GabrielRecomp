#!/usr/bin/env python3
"""Mutation check of the harness's own gates (harness-engineering P6).

Each mutant breaks one decision the harness makes (crash ignored, FAIL swallowed by the verdict,
environment scrub removed, ...). The test suite MUST fail for every one of them; a mutant that
survives means a gate is not actually protected by a test.

Runs on a COPY of harness/ in a temp dir; the real files are never touched.

    py -3 harness/mutation_check.py [--only NAME]
Exit 0 only if every mutant is DETECTED.
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HARNESS = Path(__file__).resolve().parent
NL = "\n"

# (name, file, old, new, test module that must fail)
MUTANTS = [
    ("crash-ignored", "vhlib/checks.py", 'if f["crashes"]:' + NL + '        c = f["crashes"][0]',
     'if False:' + NL + '        c = f["crashes"][0]', "test_checks"),
    ("bugcheck-ignored", "vhlib/checks.py", "if bad:" + NL + "        codes", "if False:" + NL + "        codes", "test_checks"),
    ("wild-icall-limit-widened", "vhlib/checks.py", "if n > mx:", "if n > mx + 1000000:", "test_checks"),
    ("open-loop-limit-widened", "vhlib/checks.py", "if v > limit and not any", "if v > limit * 1000 and not any", "test_checks"),
    ("fps-floor-ignored", "vhlib/checks.py", 'return _r(PASS if got >= need else FAIL, f"median fps',
     'return _r(PASS, f"median fps', "test_checks"),
    ("early-exit-passes", "vhlib/checks.py", 'return _r(FAIL, f"process exited by itself',
     'return _r(PASS, f"process exited by itself', "test_checks"),
    ("unknown-is-healthy", "vhlib/checks.py",
     'return _r(BLOCKED, "no [D3D11] fps samples in the log: cannot measure")' + NL + '    need, got = float(p["value"]), f["fps"]["median"]',
     'return _r(PASS, "no samples")' + NL + '    need, got = float(p["value"]), f["fps"]["median"]', "test_checks"),
    ("verdict-swallows-fail", "vhlib/checks.py", "if FAIL in states:" + NL + '        return "FAILED"',
     "if False:" + NL + '        return "FAILED"', "test_checks"),
    ("verdict-swallows-blocked", "vhlib/checks.py", "if BLOCKED in states:" + NL + '        return "BLOCKED"',
     "if False:" + NL + '        return "BLOCKED"', "test_checks"),
    ("missing-milestone-passes", "vhlib/checks.py", 'return _r(NOT_REACHED, f"milestone', 'return _r(PASS, f"milestone', "test_checks"),
    ("raising-check-passes", "vhlib/checks.py", 'res = _r(BLOCKED, f"check raised', 'res = _r(PASS, f"check raised', "test_checks"),
    ("crash-pattern-broken", "vhlib/logparse.py", 'RE_CRASH = re.compile(r"^\\[CRASH\\] (.*)")',
     'RE_CRASH = re.compile(r"^\\[XCRASH\\] (.*)")', "test_logparse"),
    ("icall-pattern-broken", "vhlib/logparse.py", "is not code -- skipped", "is not code -- skippedX", "test_logparse"),
    ("env-scrub-removed", "vhlib/runner.py", "env = {k: src[k] for k in HOST_ENV_KEEP if k in src}", "env = dict(src)", "test_runner"),
    ("save-not-isolated", "vhlib/runner.py", 'env["RECOMP_SAVE_DIR"] = str(save_dir)', "pass", "test_runner"),
    ("partition-root-not-isolated", "vhlib/runner.py", 'env["RECOMP_PARTITION_ROOT"] = str(save_dir.parent / "partitions")',
     "pass", "test_partition_root"),
    ("gate-ignores-marker", "vhlib/runner.py", "    if not exe_has_isolation_marker(exe):", "    if False:", "test_partition_root"),
    ("gate-trusts-custom-command", "vhlib/runner.py", "    if exe_cmd:" + NL + '        raise HarnessError("BLOCKED: partition',
     "    if False:" + NL + '        raise HarnessError("BLOCKED: partition', "test_partition_root"),
    ("busy-instance-ignored", "vhlib/runner.py", "        if pids:" + NL + "            return blocked",
     "        if False:" + NL + "            return blocked", "test_runner"),
    ("unknown-process-table-is-free", "vhlib/runner.py", "        if pids is None:" + NL + "            return blocked",
     "        if False:" + NL + "            return blocked", "test_runner"),
    ("hang-not-detected", "vhlib/runner.py", "elif now - last_change >= stall_secs:", "elif False:", "test_runner"),
    ("child-left-running", "vhlib/runner.py", "        if proc.poll() is None:" + NL + "            kill_tree(proc.pid)",
     "        if False:" + NL + "            kill_tree(proc.pid)", "test_runner"),
    ("manifest-env-unfiltered", "vhlib/runner.py", 'filter_env(env).items()}', 'env.items()}', "test_runner"),
    ("seed-moved-not-copied", "vhlib/runner.py", 'shutil.copytree(sp, save_dir / "UDATA", dirs_exist_ok=True)',
     'shutil.move(str(sp), str(save_dir / "UDATA"))', "test_runner"),
    ("monkey-may-pause", "vhlib/pad.py", '("lup", 5, (1200, 2800))', '("start", 5, (1200, 2800))', "test_runner"),
    ("verified-without-completed-run", "vhlib/bugs.py", 'if res["verdict"] != "COMPLETED":' + NL + "            raise HarnessError(f\"run verdict is {res['verdict']}, not COMPLETED",
     'if False:' + NL + "            raise HarnessError(f\"run verdict is {res['verdict']}, not COMPLETED", "test_bugs"),
    ("fake-run-accepted-as-evidence", "vhlib/bugs.py", 'if man.get("level") != "L2":', "if False:", "test_bugs"),
    ("other-bugs-run-accepted", "vhlib/bugs.py", 'if man.get("bug") != bug_id:', "if False:", "test_bugs"),
    ("control-requirement-removed", "vhlib/bugs.py", "        if new == \"verified\":" + NL + "            # A clean run only means", "        if False:" + NL + "            # A clean run only means", "test_bugs"),
    ("control-must-have-failed", "vhlib/bugs.py", 'if cres["verdict"] != "FAILED":', "if False:", "test_bugs"),
    ("human-gate-removed", "vhlib/bugs.py", 'if bug.get("needs_human") and new == "verified" and not reason.strip():', "if False:", "test_bugs"),
    ("reopen-without-failure", "vhlib/bugs.py", 'if res["verdict"] != "FAILED":' + NL + "            raise HarnessError(f\"run verdict is {res['verdict']}: reopening",
     'if False:' + NL + "            raise HarnessError(f\"run verdict is {res['verdict']}: reopening", "test_bugs"),
]


def run_mutant(tmp_root: Path, name: str, rel: str, old: str, new: str, module: str) -> str:
    work = tmp_root / name
    shutil.copytree(HARNESS, work / "harness", ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    target = work / "harness" / rel
    text = target.read_text(encoding="utf-8")
    if text.count(old) != 1:
        return f"APPLY_FAILED (pattern found {text.count(old)}x: code drifted, update the mutant)"
    target.write_bytes(text.replace(old, new).encode("utf-8"))
    r = subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", str(work / "harness" / "tests"),
                        "-p", f"{module}.py"], capture_output=True, text=True, errors="replace", timeout=600)
    return "SURVIVED" if r.returncode == 0 else "DETECTED"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only")
    ap.add_argument("--from", dest="start", help="skip mutants before this name (resume after an interrupted run)")
    a = ap.parse_args()
    # Baseline first: the unmutated suite must pass, otherwise "DETECTED" proves nothing.
    base = subprocess.run([sys.executable, "-m", "unittest", "discover", "-s", str(HARNESS / "tests")],
                          capture_output=True, text=True, errors="replace")
    if base.returncode != 0:
        print("baseline suite FAILS; mutation results would be meaningless:\n" + base.stderr[-1500:])
        return 2
    results = {}
    with tempfile.TemporaryDirectory() as td:
        names = [m[0] for m in MUTANTS]
        skip_until = names.index(a.start) if a.start else 0
        for i, (name, rel, old, new, module) in enumerate(MUTANTS):
            if i < skip_until or (a.only and a.only != name):
                continue
            results[name] = run_mutant(Path(td), name, rel, old, new, module)
            print(f"{results[name]:<10} {name}", flush=True)
    bad = {k: v for k, v in results.items() if v != "DETECTED"}
    print(f"\n{len(results) - len(bad)}/{len(results)} mutants detected")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
