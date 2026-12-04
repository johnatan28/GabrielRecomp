"""Bug registry: harness/bugs/VH-NNN.toml, one file per bug, committed (text only, no game data).

A bug is more than a note: it carries machine-checkable detectors and a repro scenario, so
"fixed" can be proven by a run instead of declared.

Status lifecycle (enforced by `set_status`):
  open -> fix-unverified -> verified          (verified needs a COMPLETED run of the repro scenario)
  open|fix-unverified -> not-reproduced       (needs a run id as evidence)
  any  -> wontfix                             (needs a reason)
  verified -> open                            (regression; needs a run id showing the detector FAILED)
  needs_human bugs: `verified` additionally needs --reason naming who confirmed it by eye/ear.
"""
from __future__ import annotations

import re
from pathlib import Path

from .common import HARNESS, HarnessError, load_toml, read_json, safe_id, utc_now

BUGS = HARNESS / "bugs"
STATUSES = ("open", "fix-unverified", "verified", "not-reproduced", "wontfix")
AREAS = ("audio", "gpu", "kernel", "input", "perf", "boot", "save", "other")
ID_RE = re.compile(r"^VH-\d{3,}$")

TEMPLATE = '''id = "{id}"
title = "{title}"
status = "open"
area = "{area}"
reported = "{date}"
reported_by = "{by}"

# What the player/dev saw, in their words. Then what is NOT known.
symptom = """
{symptom}
"""

# Pointers to evidence (log names, notes sections, run ids). Never game data.
evidence = []

# Working theory. Mark it as a hypothesis until a run or an address proves it.
hypothesis = ""

# true = a human must confirm the fix by eye/ear (visual/audio): `verified` then also needs --reason.
needs_human = false

# Scenario in harness/scenarios/ that reproduces it (empty = no scripted repro yet).
repro_scenario = ""

# Machine-checkable detectors added to the repro scenario's checks when verifying this bug.
# Example:
# [[detector]]
# id = "max_opens_per_file"
# value = 200
'''


def list_bugs() -> list[dict]:
    out = []
    for p in sorted(BUGS.glob("VH-*.toml")):
        d = load_toml(p)
        d["_path"] = str(p)
        out.append(d)
    return out


def load_bug(bug_id: str) -> dict:
    if not ID_RE.match(bug_id):
        raise HarnessError(f"invalid bug id {bug_id!r} (expected VH-001)")
    p = BUGS / f"{bug_id}.toml"
    d = load_toml(p)
    if d.get("id") != bug_id:
        raise HarnessError(f"{p.name}: id field {d.get('id')!r} does not match the file name")
    if d.get("status") not in STATUSES:
        raise HarnessError(f"{p.name}: invalid status {d.get('status')!r}")
    d["_path"] = str(p)
    return d


def next_id() -> str:
    nums = [int(p.stem.split("-")[1]) for p in BUGS.glob("VH-*.toml") if re.match(r"VH-\d+$", p.stem)]
    return f"VH-{(max(nums) + 1 if nums else 1):03d}"


def new_bug(title: str, area: str, symptom: str, by: str = "dev") -> Path:
    if area not in AREAS:
        raise HarnessError(f"area must be one of {', '.join(AREAS)}")
    if not title.strip() or '"' in title or "\n" in title:
        raise HarnessError("title must be a non-empty single line without double quotes")
    bid = next_id()
    BUGS.mkdir(parents=True, exist_ok=True)
    p = BUGS / f"{bid}.toml"
    p.write_text(TEMPLATE.format(id=bid, title=title.strip(), area=area, date=utc_now().date().isoformat(),
                                 by=by.replace('"', ""), symptom=symptom.replace('"""', "'''").strip()),
                 encoding="utf-8", newline="\n")
    return p


def detectors(bug: dict) -> list[dict]:
    return list(bug.get("detector", []))


def set_status(bug_id: str, new: str, run_dir: Path | None = None, reason: str = "",
               control_dir: Path | None = None, no_control: bool = False) -> None:
    """Change status ONLY with evidence. Rewrites the `status =` line and appends a [[history]] entry."""
    if new not in STATUSES:
        raise HarnessError(f"status must be one of {', '.join(STATUSES)}")
    bug = load_bug(bug_id)
    old = bug["status"]
    if new == old:
        raise HarnessError(f"{bug_id} is already {old}")
    evidence_run = None
    control_note = None
    if new in ("wontfix", "fix-unverified"):
        if not reason.strip():
            raise HarnessError(f"{new} needs --reason" + (" (what changed; commit id)" if new == "fix-unverified" else ""))
    elif new in ("verified", "not-reproduced"):
        if run_dir is None:
            raise HarnessError(f"{new} needs --run <run id> as evidence")
        if not bug.get("repro_scenario") or not detectors(bug):
            raise HarnessError(f"{bug_id} has no repro_scenario/detectors: nothing can prove it {new}")
        res = read_json(run_dir / "result.json")
        man = read_json(run_dir / "run_manifest.json")
        if man.get("level") != "L2":
            raise HarnessError(f"run {man['run_id']} is level {man.get('level')}: only a real (L2) run is evidence")
        if man.get("bug") != bug_id:
            raise HarnessError(f"run {man['run_id']} was not made by `vh.py bug verify {bug_id}` "
                               "(its detectors were not applied)")
        if res["verdict"] != "COMPLETED":
            raise HarnessError(f"run verdict is {res['verdict']}, not COMPLETED: cannot mark {new}")
        evidence_run = man["run_id"]
        if new == "verified":
            # A clean run only means something if the same scenario FAILS without the fix (a control).
            if control_dir is not None:
                cres = read_json(control_dir / "result.json")
                cman = read_json(control_dir / "run_manifest.json")
                if cman.get("level") != "L2" or cman.get("bug") != bug_id or cman.get("scenario") != man.get("scenario"):
                    raise HarnessError("control run must be a real (L2) run of the same bug and scenario")
                if cres["verdict"] != "FAILED":
                    raise HarnessError(f"control run verdict is {cres['verdict']}: a control must have FAILED "
                                       "(the bug reproducing before the fix)")
                if cman["started_utc"] >= man["started_utc"]:
                    raise HarnessError("control run must be older than the verifying run")
                control_note = cman["run_id"]
            elif no_control:
                if not reason.strip():
                    raise HarnessError("--no-control needs --reason (why no failing baseline exists)")
                control_note = "none"
            else:
                raise HarnessError(f"{bug_id}: verified needs --control <run id of a FAILED run of this scenario "
                                   "before the fix> (otherwise a clean run proves nothing), or --no-control with --reason")
        if bug.get("needs_human") and new == "verified" and not reason.strip():
            raise HarnessError(f"{bug_id} is a perceptual bug (needs_human): detectors cannot prove it fixed. "
                               "Pass --reason \"<who looked/listened, on which build, what they saw>\"")
    elif new == "open":
        if run_dir is None:
            raise HarnessError("reopening needs --run <run id> whose verdict is FAILED")
        res = read_json(run_dir / "result.json")
        if res["verdict"] != "FAILED":
            raise HarnessError(f"run verdict is {res['verdict']}: reopening needs a FAILED run")
        evidence_run = run_dir.name
    p = Path(bug["_path"])
    text = p.read_text(encoding="utf-8")
    text, n = re.subn(r'(?m)^status = "[^"]*"', f'status = "{new}"', text, count=1)
    if n != 1:
        raise HarnessError(f"{p.name}: no status line to rewrite")
    entry = (f'\n[[history]]\nat = "{utc_now().isoformat(timespec="seconds")}"\nfrom = "{old}"\nto = "{new}"\n'
             + (f'run = "{evidence_run}"\n' if evidence_run else "")
             + (f'control = "{control_note}"\n' if control_note else "")
             + (f'reason = "{reason.strip().replace(chr(34), chr(39)).replace(chr(92), '/').replace(chr(10), ' ')}"\n' if reason.strip() else ""))
    p.write_text(text.rstrip("\n") + "\n" + entry, encoding="utf-8", newline="\n")
    load_bug(bug_id)        # re-parse: never leave a registry file that no longer loads
