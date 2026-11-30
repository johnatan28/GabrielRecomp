"""Sampling profiler for a running GabrielRecomp.exe (Windows x64, no SDK tools).

Every --interval ms it suspends each thread of the process, reads RIP
(GetThreadContext), resumes it, and at the end resolves the samples with
dbghelp against the PDB next to the exe (configure with -DVH_PROFILE_SYMBOLS=ON).

    py -3 scripts/prof.py [--pid N] [--delay 60] [--seconds 20] [--interval 2] [--top 25]

Report: per thread (start routine, CPU % from GetThreadTimes, share of samples
that were waiting in the kernel), then the hottest functions per busy thread.
Recompiled guest functions (sub_XXXXXXXX) are also summed as one "guest code"
bucket per thread.
"""
import argparse
import collections
import ctypes
import ctypes.wintypes as wt
import sys
import time

import psutil

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
ntdll = ctypes.WinDLL("ntdll")
dbghelp = ctypes.WinDLL("dbghelp")

PROCESS_ALL = 0x0400 | 0x0010 | 0x1000   # QUERY_INFORMATION | VM_READ | QUERY_LIMITED
THREAD_ACCESS = 0x0002 | 0x0008 | 0x0040  # SUSPEND_RESUME | GET_CONTEXT | QUERY_INFORMATION
CONTEXT_CONTROL = 0x00100001

k32.OpenProcess.restype = wt.HANDLE
k32.OpenThread.restype = wt.HANDLE
k32.SuspendThread.argtypes = [wt.HANDLE]
k32.ResumeThread.argtypes = [wt.HANDLE]
k32.GetThreadContext.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.CloseHandle.argtypes = [wt.HANDLE]
ntdll.NtQueryInformationThread.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p,
                                           wt.ULONG, ctypes.c_void_p]


class SYMBOL_INFO(ctypes.Structure):
    _fields_ = [("SizeOfStruct", wt.ULONG), ("TypeIndex", wt.ULONG),
                ("Reserved", ctypes.c_uint64 * 2), ("Index", wt.ULONG),
                ("Size", wt.ULONG), ("ModBase", ctypes.c_uint64), ("Flags", wt.ULONG),
                ("Value", ctypes.c_uint64), ("Address", ctypes.c_uint64),
                ("Register", wt.ULONG), ("Scope", wt.ULONG), ("Tag", wt.ULONG),
                ("NameLen", wt.ULONG), ("MaxNameLen", wt.ULONG), ("Name", ctypes.c_char * 512)]


dbghelp.SymInitialize.argtypes = [wt.HANDLE, ctypes.c_char_p, wt.BOOL]
dbghelp.SymFromAddr.argtypes = [wt.HANDLE, ctypes.c_uint64, ctypes.POINTER(ctypes.c_uint64),
                                ctypes.POINTER(SYMBOL_INFO)]
dbghelp.SymSetOptions.argtypes = [wt.DWORD]

class ADDRESS64(ctypes.Structure):
    _fields_ = [("Offset", ctypes.c_uint64), ("Segment", ctypes.c_uint16), ("Mode", ctypes.c_uint32)]


class STACKFRAME64(ctypes.Structure):
    _fields_ = [("AddrPC", ADDRESS64), ("AddrReturn", ADDRESS64), ("AddrFrame", ADDRESS64),
                ("AddrStack", ADDRESS64), ("AddrBStore", ADDRESS64), ("FuncTableEntry", ctypes.c_void_p),
                ("Params", ctypes.c_uint64 * 4), ("Far", wt.BOOL), ("Virtual", wt.BOOL),
                ("Reserved", ctypes.c_uint64 * 3), ("KdHelp", ctypes.c_ubyte * 112)]


dbghelp.StackWalk64.argtypes = [wt.DWORD, wt.HANDLE, wt.HANDLE, ctypes.POINTER(STACKFRAME64),
                                ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
                                ctypes.c_void_p]
CONTEXT_FULL = 0x0010000B

WAIT_NAMES = ("NtWait", "ZwWait", "NtDelayExecution", "ZwDelayExecution", "NtRemoveIoCompletion",
              "ZwRemoveIoCompletion", "NtUserMsgWaitForMultipleObjects", "NtUserGetMessage",
              "NtAlertThreadByThreadId", "ZwAlertThreadByThreadId", "NtWaitForAlertByThreadId",
              "NtSignalAndWaitForSingleObject", "NtUserPeekMessage", "NtGdiDdDDI",
              "NtYieldExecution", "ZwYieldExecution")


_HPROC = [None]
_CACHE = {}


def sym_of(addr):
    if addr in _CACHE:
        return _CACHE[addr]
    si = SYMBOL_INFO()
    si.SizeOfStruct = 88   # sizeof(SYMBOL_INFO) with Name[1]
    si.MaxNameLen = 511
    disp = ctypes.c_uint64()
    if dbghelp.SymFromAddr(_HPROC[0], addr, ctypes.byref(disp), ctypes.byref(si)):
        name = si.Name.decode(errors="replace")
    else:
        name = "?%X" % addr
    _CACHE[addr] = name
    return name


def find_pid():
    for p in psutil.process_iter(["name"]):
        if (p.info["name"] or "").lower() == "gabrielrecomp.exe":
            return p.pid
    return None


def thread_start(h):
    addr = ctypes.c_uint64()
    if ntdll.NtQueryInformationThread(h, 9, ctypes.byref(addr), 8, None) == 0:
        return addr.value
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pid", type=int)
    ap.add_argument("--delay", type=float, default=0.0, help="seconds to wait before sampling")
    ap.add_argument("--seconds", type=float, default=20.0)
    ap.add_argument("--interval", type=float, default=2.0, help="ms between sweeps")
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--wait-for", type=float, default=30.0, help="seconds to wait for the process")
    ap.add_argument("--stacks", default="nv2a_ack_thread",
                    help="start-routine name of the thread whose call stacks are walked")
    ap.add_argument("--callers", default="strchr,RtlQueryPerformanceCounter,kernel_clock_ms,"
                    "memmove,NtWriteFile,lit_color,fetch_attr,sparse_hash",
                    help="functions whose callers are reported for the --stacks thread")
    ap.add_argument("--dump-stacks", action="store_true",
                    help="print every thread's symbolised stack once and exit (hang diagnosis)")
    ap.add_argument("--launch", metavar="LOG",
                    help="start build/Release/GabrielRecomp.exe (env as given), stderr+stdout to LOG,"
                         " and kill it after sampling")
    a = ap.parse_args()

    child = None
    if a.launch:
        import subprocess
        log = open(a.launch, "wb")
        child = subprocess.Popen([r"build\Release\GabrielRecomp.exe"], stdout=log,
                                 stderr=subprocess.STDOUT)
    pid = a.pid or (child.pid if child else None)
    t_end = time.time() + a.wait_for
    while not pid and time.time() < t_end:
        pid = find_pid()
        if not pid:
            time.sleep(0.5)
    if not pid:
        sys.exit("GabrielRecomp.exe not running")
    time.sleep(a.delay)
    proc = psutil.Process(pid)
    hproc = k32.OpenProcess(PROCESS_ALL, False, pid)
    _HPROC[0] = hproc

    dbghelp.SymSetOptions(0x2 | 0x4 | 0x10)  # UNDNAME | DEFERRED_LOADS | LOAD_LINES
    if not dbghelp.SymInitialize(hproc, None, True):
        print("SymInitialize failed", ctypes.get_last_error())
    if a.dump_stacks:
        dump_all_stacks(proc, hproc)
        return
    stacks = collections.Counter()            # tuple(pc...) for the --stacks thread
    fta = ctypes.cast(dbghelp.SymFunctionTableAccess64, ctypes.c_void_p)
    gmb = ctypes.cast(dbghelp.SymGetModuleBase64, ctypes.c_void_p)
    walk_tid = None
    ctx_raw = ctypes.create_string_buffer(1232 + 16)
    ctx = (ctypes.addressof(ctx_raw) + 15) & ~15
    handles, starts = {}, {}
    samples = collections.defaultdict(collections.Counter)   # tid -> Counter(rip)
    cpu0 = {t.id: t.user_time + t.system_time for t in proc.threads()}
    t0 = time.perf_counter()
    sweeps = 0
    tids, t_list = [], 0.0
    while time.perf_counter() - t0 < a.seconds:
        if time.perf_counter() - t_list > 1.0:      # psutil's thread walk is slow
            tids = [t.id for t in proc.threads()]
            t_list = time.perf_counter()
        for tid in tids:
            t = type("T", (), {"id": tid})
            h = handles.get(t.id)
            if h is None:
                h = k32.OpenThread(THREAD_ACCESS, False, t.id)
                handles[t.id] = h
                starts[t.id] = thread_start(h) if h else 0
            if not h:
                continue
            if walk_tid is None and starts.get(t.id) and sym_of(starts[t.id]) == a.stacks:
                walk_tid = t.id
            if k32.SuspendThread(h) == 0xFFFFFFFF:
                continue
            walk = t.id == walk_tid
            ctypes.c_uint32.from_address(ctx + 0x30).value = CONTEXT_FULL if walk else CONTEXT_CONTROL
            if k32.GetThreadContext(h, ctx):
                rip = ctypes.c_uint64.from_address(ctx + 0xF8).value
                samples[t.id][rip] += 1
                if walk:
                    f = STACKFRAME64()
                    f.AddrPC.Offset = rip; f.AddrPC.Mode = 3
                    f.AddrStack.Offset = ctypes.c_uint64.from_address(ctx + 0x98).value; f.AddrStack.Mode = 3
                    f.AddrFrame.Offset = ctypes.c_uint64.from_address(ctx + 0xA0).value; f.AddrFrame.Mode = 3
                    pcs = []
                    while len(pcs) < 10 and dbghelp.StackWalk64(0x8664, hproc, h, ctypes.byref(f), ctx,
                                                              None, fta, gmb, None):
                        if not f.AddrPC.Offset:
                            break
                        pcs.append(f.AddrPC.Offset)
                    stacks[tuple(pcs)] += 1
            k32.ResumeThread(h)
        sweeps += 1
        time.sleep(a.interval / 1000.0)
    wall = time.perf_counter() - t0
    cpu1 = {t.id: t.user_time + t.system_time for t in proc.threads()}
    try:
        report(a, pid, hproc, samples, starts, cpu0, cpu1, wall, sweeps)
        report_callers(a, stacks)
    finally:
        if child:
            child.kill()


def report(a, pid, hproc, samples, starts, cpu0, cpu1, wall, sweeps):

    sym = sym_of

    print("pid %d, %d sweeps over %.1f s" % (pid, sweeps, wall))
    rows = []
    for tid, c in samples.items():
        n = sum(c.values())
        fn = collections.Counter()
        for rip, k in c.items():
            fn[sym(rip)] += k
        wait = sum(k for f, k in fn.items() if f.startswith(WAIT_NAMES))
        cpu = (cpu1.get(tid, 0) - cpu0.get(tid, 0)) / wall * 100
        rows.append((cpu, tid, n, wait, fn))
    rows.sort(reverse=True)
    print("\n%-7s %6s %6s  %s" % ("tid", "cpu%", "wait%", "start routine"))
    for cpu, tid, n, wait, fn in rows:
        print("%-7d %6.1f %6.1f  %s" % (tid, cpu, 100.0 * wait / max(n, 1), sym(starts.get(tid, 0))))
    for cpu, tid, n, wait, fn in rows:
        if cpu < 15:
            continue
        busy = n - wait
        guest = sum(k for f, k in fn.items() if f.startswith("sub_"))
        print("\n== thread %d (%s) cpu %.1f%%, %d samples, %d busy, guest code %.1f%% of busy"
              % (tid, sym(starts.get(tid, 0)), cpu, n, busy, 100.0 * guest / max(busy, 1)))
        for f, k in fn.most_common(a.top):
            if f.startswith(WAIT_NAMES):
                continue
            print("  %5.1f%%  %s" % (100.0 * k / max(busy, 1), f))


def dump_all_stacks(proc, hproc):
    fta = ctypes.cast(dbghelp.SymFunctionTableAccess64, ctypes.c_void_p)
    gmb = ctypes.cast(dbghelp.SymGetModuleBase64, ctypes.c_void_p)
    ctx_raw = ctypes.create_string_buffer(1232 + 16)
    ctx = (ctypes.addressof(ctx_raw) + 15) & ~15
    for t in proc.threads():
        h = k32.OpenThread(THREAD_ACCESS, False, t.id)
        if not h:
            continue
        start = thread_start(h)
        k32.SuspendThread(h)
        ctypes.c_uint32.from_address(ctx + 0x30).value = CONTEXT_FULL
        pcs = []
        if k32.GetThreadContext(h, ctx):
            f = STACKFRAME64()
            f.AddrPC.Offset = ctypes.c_uint64.from_address(ctx + 0xF8).value; f.AddrPC.Mode = 3
            f.AddrStack.Offset = ctypes.c_uint64.from_address(ctx + 0x98).value; f.AddrStack.Mode = 3
            f.AddrFrame.Offset = ctypes.c_uint64.from_address(ctx + 0xA0).value; f.AddrFrame.Mode = 3
            while len(pcs) < 24 and dbghelp.StackWalk64(0x8664, hproc, h, ctypes.byref(f), ctx,
                                                      None, fta, gmb, None):
                if not f.AddrPC.Offset:
                    break
                pcs.append(f.AddrPC.Offset)
        k32.ResumeThread(h)
        k32.CloseHandle(h)
        print("\n-- thread %d (%s) cpu %.1fs" % (t.id, sym_of(start), t.user_time + t.system_time))
        for pc in pcs:
            print("     %s" % sym_of(pc))


def report_callers(a, stacks):
    if not stacks:
        return
    want = [w for w in a.callers.split(",") if w]
    total = sum(stacks.values())
    print("\n== call stacks of %s: %d samples" % (a.stacks, total))
    for w in want:
        by = collections.Counter()
        n = 0
        for pcs, k in stacks.items():
            names = [sym_of(pc) for pc in pcs]
            if names and names[0] == w:
                n += k
                by[" <- ".join(names[1:5])] += k
        if not n:
            continue
        print("\n  %s: %.1f%% of samples" % (w, 100.0 * n / total))
        for chain, k in by.most_common(6):
            print("    %5.1f%%  %s" % (100.0 * k / n, chain))
    incl = collections.Counter()
    for pcs, k in stacks.items():
        for nm in set(sym_of(pc) for pc in pcs):
            incl[nm] += k
    print("\n  inclusive (function anywhere on the stack):")
    for nm, k in incl.most_common(30):
        print("    %5.1f%%  %s" % (100.0 * k / total, nm))


if __name__ == "__main__":
    main()
