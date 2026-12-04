"""Stand-in for GabrielRecomp.exe in harness tests. Starts as a REAL process and writes the same log
formats the real emitters use (stderr), so the runner's process handling is exercised for real.

    python fake_game.py <mode> [seconds]

modes: ok | crash | early-exit | hang | icall | loop | env | bugcheck
"""
import os
import sys
import time

mode = sys.argv[1] if len(sys.argv) > 1 else "ok"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 30.0


def w(s):
    sys.stderr.write(s + "\r\n")
    sys.stderr.flush()


w("=== GabrielRecomp - Van Helsing (Xbox) - Static Recompilation ===")
w("  [FBWIN] framebuffer window open (640x480)")
w("  [FILE] d:\\data\\sounds\\xmn.xib (disp 1 opts 0x48 from 0x000F883C) -> 0x00000000")
w("[UNIMPL] untranslated instruction REACHED: `cli` at 0x00207A68 (a no-op; set RECOMP_UNIMPL_TRAP=1 to stop here)")

if mode == "env":
    for k in sorted(os.environ):
        if k.startswith(("RECOMP_", "VH_")):
            w(f"ENV {k}={os.environ[k]}")
    w(f"ENVCOUNT_NONHOST {sum(1 for k in os.environ if k.startswith(('RECOMP_', 'VH_')))}")
    sd = os.environ.get("RECOMP_SAVE_DIR", "")
    w(f"SAVEDIR_EXISTS {os.path.isdir(sd)} SEED_PRESENT {os.path.exists(os.path.join(sd, 'UDATA', '56550029', 'SaveMeta.xbx'))}")
elif mode == "crash":
    w("[CRASH] Access violation at RIP=0x7FFE6FAE1FEB, fault addr=0xC9 (read)")
    w("  Xbox regs: eax=0x00000000 ecx=0x00000000 edx=0x00000000 esp=0x00000000")
    sys.exit(1)
elif mode == "early-exit":
    w("[D3D11] 60.0 fps, 1000 draws, 100000 tris, 10 clears in 10.0 s | rc 0 ffp 1")
    sys.exit(0)
elif mode == "icall":
    w("[ICALL] target 0xCCCCCCC0 is not code -- skipped 10 time(s) (null or wild function pointer, at call #638253)")
elif mode == "bugcheck":
    w("  [KERNEL] *** KeBugCheck: code=0x0000000A ***")
elif mode == "loop":
    for _ in range(600):
        w("  [FILE] d:\\data\\sounds\\xmu0_6.xib (disp 1 opts 0x48 from 0x000F883C) -> 0x00000000")
elif mode == "hang":
    time.sleep(secs)           # silent: the harness must notice the log stopped growing
    sys.exit(0)

t_end = time.time() + secs
n = 0
while time.time() < t_end:
    n += 1
    w("[D3D11] 60.0 fps, 1000 draws, 100000 tris, 10 clears in 10.0 s | rc 0 ffp 1")
    time.sleep(0.2)
