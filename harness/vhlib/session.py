"""Interactive sessions: a real game kept alive between CLI calls so a person (or an agent) can press buttons,
look at the window and decide the next press. Used to *produce* checkpoints (saves) that scenarios then replay.

    vh.py session start NAME [--seed logs/save_backup_X] [--profile dev]
    vh.py session press NAME lup:2000 a:200 ...      # RECOMP_PAD_LIVE lines, serialised by the toolkit (hold + 200 ms)
    vh.py session shot NAME                          # PNG of the window -> prints the path
    vh.py session status NAME
    vh.py session stop NAME [--save-as save_backup_Y]

Same guarantees as `run`: isolated RECOMP_SAVE_DIR (optionally seeded with a COPY), scrubbed environment, refuses to
start while another GabrielRecomp.exe runs, kills only its own process tree. A session never grades anything: it is a
tool for getting somewhere, not evidence (no run_manifest, no verdict).
"""
from __future__ import annotations

import re
import shutil
import subprocess
import time
from pathlib import Path

from . import runner
from .common import OUT, ROOT, HarnessError, filter_env, read_json, rel, safe_id, utc_now, write_json
from .logparse import parse_file

SESSIONS = OUT / "sessions"
PRESS = re.compile(r"^[a-z]+(\+[a-z]+)*(:\d{1,5})?$")
MAX_HOLD_MS = 60000


def _dir(name: str) -> Path:
    return SESSIONS / safe_id(name, "session name")


def _state(name: str) -> dict:
    return read_json(_dir(name) / "session.json")


def _alive(pid: int) -> bool:
    return pid in (runner.running_instances() or [])


def start(name: str, seed: str | None = None, profile: str = "dev", exe: Path | None = None,
          exe_cmd: list[str] | None = None, preflight: bool = True, sessions_dir: Path | None = None,
          mute: bool = True, extra_env: dict | None = None, dump: bool = False) -> dict:
    d = (sessions_dir or SESSIONS) / safe_id(name, "session name")
    if d.exists():
        raise HarnessError(f"session {name} already exists ({rel(d)}); stop it or pick another name")
    exe = Path(exe) if exe else runner.DEFAULT_EXE
    if not exe_cmd:
        if not exe.exists():
            raise HarnessError(f"exe not found: {rel(exe)}")
        if not (ROOT / "game" / "default.xbe").exists():
            raise HarnessError("game/default.xbe missing")
    if preflight:
        pids = runner.running_instances()
        if pids is None:
            raise HarnessError("BLOCKED_UNKNOWN: cannot read the process table")
        if pids:
            raise HarnessError(f"{runner.IMAGE} already running (pid {', '.join(map(str, pids))}): not touching it")
    if profile not in runner.load_profiles():
        raise HarnessError(f"unknown profile {profile!r}")
    save = d / "save"
    if len(str(save)) > runner.MAX_SAVE_DIR_LEN:
        raise HarnessError("session save path too long for the toolkit; use a shorter session name")
    save.mkdir(parents=True)
    if seed:
        sp = (ROOT / seed).resolve()
        if ROOT not in sp.parents or not sp.is_dir():
            d_ = d
            shutil.rmtree(d_, ignore_errors=True)
            raise HarnessError(f"seed {seed} must be an existing folder inside the repo")
        shutil.copytree(sp, save / "UDATA", dirs_exist_ok=True)
    live = d / "pad_live.txt"
    live.write_bytes(b"")
    env = runner.build_env({"mute": mute}, profile, save)
    env["RECOMP_PAD_LIVE"] = str(live)
    if dump:                                  # frame dump for `vh.py mark` (only written while its flag file exists)
        (d / "dump").mkdir(exist_ok=True)
        env["VH_PRESENT_DUMP"] = str(d / "dump" / "f")
    for k, v in (extra_env or {}).items():
        if not re.fullmatch(r"(RECOMP|VH|XBOX)_[A-Z0-9_]+", k) or k in ("RECOMP_SAVE_DIR", "RECOMP_PAD_LIVE"):
            raise HarnessError(f"--set {k}: only RECOMP_*/VH_*/XBOX_* names, and not the save dir or pad file")
        env[k] = str(v)
    log = open(d / "run.log", "wb")
    proc = subprocess.Popen(exe_cmd or [str(exe)], cwd=ROOT, env=env, stdout=subprocess.DEVNULL, stderr=log,
                            stdin=subprocess.DEVNULL,
                            creationflags=getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0)
                            | getattr(subprocess, "DETACHED_PROCESS", 0))
    log.close()
    st = {"name": name, "pid": proc.pid, "started_utc": utc_now().isoformat(timespec="seconds"), "seed": seed,
          "profile": profile, "exe": rel(exe), "env": {k: v.replace(str(d), "<session>") for k, v in filter_env(env).items()},
          "presses": 0}
    write_json(d / "session.json", st)
    return st


def press(name: str, entries: list[str], sessions_dir: Path | None = None) -> int:
    d = (sessions_dir or SESSIONS) / safe_id(name, "session name")
    st = read_json(d / "session.json")
    for e in entries:
        if not PRESS.match(e):
            raise HarnessError(f"bad press {e!r} (want <button>[+<button>][:<hold ms>], e.g. lup:2000 or a:200)")
        hold = int(e.split(":")[1]) if ":" in e else 0
        if hold > MAX_HOLD_MS:
            raise HarnessError(f"hold {hold} ms > {MAX_HOLD_MS}")
        btn = e.split(":")[0].split("+")
        from .pad import KNOWN
        bad = [b for b in btn if b not in KNOWN]
        if bad:
            raise HarnessError(f"unknown button(s) {bad}")
    if not _alive_pid(st["pid"]):
        raise HarnessError(f"session {name} is not running (see `session status {name}`)")
    with open(d / "pad_live.txt", "ab") as f:
        for e in entries:
            f.write((e + "\n").encode("ascii"))
    st["presses"] += len(entries)
    write_json(d / "session.json", st)
    return len(entries)


def _alive_pid(pid: int) -> bool:
    pids = runner.running_instances()
    return bool(pids) and pid in pids


def restore_window() -> bool:
    """A window started detached can open minimized (client area 0x0, nothing to capture). Restore it without
    activating it, so the user's foreground window keeps the focus."""
    import ctypes
    import ctypes.wintypes as wt
    u = ctypes.WinDLL("user32")
    u.FindWindowA.restype = wt.HWND
    u.FindWindowA.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    u.IsIconic.argtypes = [wt.HWND]
    u.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
    h = u.FindWindowA(b"XboxRecompFramebuffer", None)
    if not h:
        return False
    if u.IsIconic(h):
        u.ShowWindow(h, 4)              # SW_SHOWNOACTIVATE
        time.sleep(0.5)
    return True


def bring_to_front() -> bool:
    """Best effort: restore the game window and ask Windows to put it in front (a human is about to play)."""
    import ctypes
    import ctypes.wintypes as wt
    for _ in range(60):                       # the window appears some seconds after the process starts
        if restore_window():
            break
        time.sleep(0.5)
    else:
        return False
    u = ctypes.WinDLL("user32")
    u.FindWindowA.restype = wt.HWND
    u.FindWindowA.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
    u.SetForegroundWindow.argtypes = [wt.HWND]
    h = u.FindWindowA(b"XboxRecompFramebuffer", None)
    return bool(h and u.SetForegroundWindow(h))


class MarkHotkey:
    """F8 while the game runs = `vh.py mark` for this session, without leaving the game. One beep when the 3 s recording
    starts, two when it is saved, a low one if it failed. The hotkey is global but only registered while `play` waits."""

    VK = 0x77            # F8 (the toolkit uses F9 for mouse/keyboard and F11 for fullscreen)

    def __init__(self, name: str):
        import threading
        self.name = name
        self.tid = None
        self.busy = False
        self.ok = False
        self.ready = threading.Event()
        self.thread = threading.Thread(target=self._loop, daemon=True)
        self.thread.start()
        self.ready.wait(2.0)

    @staticmethod
    def _beep(*notes):
        try:
            import winsound
            for hz, ms in notes:
                winsound.Beep(hz, ms)
        except Exception:
            pass

    def _mark(self):
        from . import marks
        self.busy = True
        try:
            self._beep((880, 120))
            target, n = marks.mark(3.0, name=self.name)
            print(f"[F8] piscada marcada: {n} quadros em {target.name}", flush=True)
            self._beep((1320, 90), (1320, 90))
        except Exception as e:
            print(f"[F8] falhou: {e}", flush=True)
            self._beep((300, 400))
        finally:
            self.busy = False

    def _loop(self):
        import ctypes
        import ctypes.wintypes as wt
        import threading
        u = ctypes.WinDLL("user32")
        self.tid = ctypes.WinDLL("kernel32").GetCurrentThreadId()
        self.ok = bool(u.RegisterHotKey(None, 1, 0x4000, self.VK))          # MOD_NOREPEAT
        self.ready.set()
        if not self.ok:
            return
        msg = wt.MSG()
        try:
            while u.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
                if msg.message == 0x0312 and not self.busy:                  # WM_HOTKEY
                    threading.Thread(target=self._mark, daemon=True).start()
        finally:
            u.UnregisterHotKey(None, 1)

    def close(self):
        if self.tid:
            import ctypes
            ctypes.WinDLL("user32").PostThreadMessageW(self.tid, 0x0012, 0, 0)   # WM_QUIT
            self.thread.join(2.0)


def play(save_name: str | None = None, seed: str | None = "logs/save_backup_postboss", profile: str = "dev",
         extra_env: dict | None = None) -> int:
    """A human plays: sound on, window in front, isolated save. When the game exits, print the triage of the log and keep
    the session's save as logs/save_backup_<name> (never overwriting) so scenarios can be built from it."""
    stamp = time.strftime("%m%d_%H%M")
    name = f"p{stamp}"
    st = start(name, seed=seed if seed and (ROOT / seed).is_dir() else None, profile=profile, mute=False, extra_env=extra_env, dump=True)
    print(f"Jogo aberto (pid {st['pid']}), save isolado em logs/harness/sessions/{name}/save")
    print(f"Seed: {st['seed'] or 'nenhum (jogo novo)'}.  Seu save real nao e tocado.")
    print("Feche a janela do jogo quando terminar (ou Ctrl+C aqui). Vou resumir a sessao e guardar o save.")
    if not bring_to_front():
        print("(nao consegui trazer a janela para a frente; procure na barra de tarefas)")
    hk = MarkHotkey(name)
    if hk.ok:
        print("Viu a sombra piscar? Aperte F8 NA HORA: 1 bipe = gravando 3 s, 2 bipes = guardado (o jogo fica lento nesses 3 s).")
    else:
        print("(F8 ocupado por outro programa: use o atalho 'Van Helsing - Marcar piscada')")
    try:
        while _alive_pid(st["pid"]):
            time.sleep(1.0)
    except KeyboardInterrupt:
        print("\nCtrl+C: encerrando o jogo desta sessao.")
    finally:
        hk.close()
    print()
    print(status(name))
    try:
        from . import marks
        print(marks.report(name))
    except Exception as e:                      # a report problem must not lose the save copy below
        print(f"(marks report failed: {e})")
    target_name = save_name or f"save_backup_play_{stamp}"
    print(stop(name, target_name))
    print(f"\nLog: logs/harness/sessions/{name}/run.log")
    print(f"Triagem: py -3 harness/vh.py triage logs/harness/sessions/{name}/run.log")
    return 0


def shot(name: str, grab=None, sessions_dir: Path | None = None) -> Path:
    d = (sessions_dir or SESSIONS) / safe_id(name, "session name")
    st = read_json(d / "session.json")
    if not _alive_pid(st["pid"]):
        raise HarnessError(f"session {name} is not running")
    if grab is None:
        restore_window()
        grab = runner._load_grab()
    if grab is None:
        raise HarnessError("screenshots need Pillow")
    (d / "shots").mkdir(exist_ok=True)
    out = d / "shots" / f"{int(time.time()) % 10_000_000:07d}.png"
    if not grab(str(out)):
        raise HarnessError("no game window to capture (still loading?)")
    return out


def status(name: str, sessions_dir: Path | None = None) -> str:
    d = (sessions_dir or SESSIONS) / safe_id(name, "session name")
    st = read_json(d / "session.json")
    alive = _alive_pid(st["pid"])
    f = parse_file(d / "run.log")
    L = [f"session {name}: {'RUNNING' if alive else 'NOT RUNNING'} pid {st['pid']}  presses sent {st['presses']}  "
         f"log lines {f['lines']}"]
    if f["fps"]:
        L.append(f"last fps {f['fps']['last']}  (median {f['fps']['median']} over {f['fps']['count']} samples)")
    if f["crashes"]:
        L.append(f"CRASH at line {f['crashes'][0]['line']}: {f['crashes'][0]['text']}")
    if f["bugchecks"]:
        L.append(f"KeBugCheck x{len(f['bugchecks'])}")
    if f["wild_icalls"]:
        L.append(f"wild ICALL x{len(f['wild_icalls'])}")
    loops = [(v, k) for k, v in f["file_opens"].items() if v >= 200]
    if loops:
        L.append("open loop: " + ", ".join(f"{k} x{v}" for v, k in sorted(loops, reverse=True)[:3]))
    saves = sorted((d / "save" / "UDATA").rglob("SaveData*")) if (d / "save" / "UDATA").exists() else []
    L.append(f"save slots on disk: {len([s for s in saves])}")
    return "\n".join(L)


def stop(name: str, save_as: str | None = None, sessions_dir: Path | None = None) -> str:
    d = (sessions_dir or SESSIONS) / safe_id(name, "session name")
    st = read_json(d / "session.json")
    if _alive_pid(st["pid"]):
        runner.kill_tree(st["pid"])
        for _ in range(40):
            if not _alive_pid(st["pid"]):
                break
            time.sleep(0.25)
    msg = f"session {name} stopped"
    if save_as:
        target = ROOT / "logs" / safe_id(save_as, "save name")
        if not save_as.startswith("save_backup_"):
            raise HarnessError("save name must start with save_backup_ (kept out of git by logs/)")
        if target.exists():
            raise HarnessError(f"{rel(target)} already exists; refusing to overwrite a save")
        src = d / "save" / "UDATA"
        if not src.is_dir():
            raise HarnessError("session has no UDATA to save")
        shutil.copytree(src, target)
        msg += f"; save copied to {rel(target)}"
    return msg
