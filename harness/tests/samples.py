"""Synthetic logs in the real emitters' formats (see harness/vhlib/logparse.py for the sources)."""

FPS = "[D3D11] {fps} fps, 277026 draws, 74713214 tris, 1785 clears in {win} s | rc 0 ffp 224293 vsh 52733 (progs 2, failed {vf}) | offscreen-last flips 0 | tex new 1 changed 0 | per frame ms: draw 1.14"

BOOT = [
    "xbox_MemoryLayoutInit: complete",
    "  [FBWIN] framebuffer window open (640x480)",
    "[UNIMPL] untranslated instruction REACHED: `cli` at 0x00207A68 (a no-op; set RECOMP_UNIMPL_TRAP=1 to stop here)",
    "[UNIMPL] untranslated instruction REACHED: `sti` at 0x00207A79 (a no-op; set RECOMP_UNIMPL_TRAP=1 to stop here)",
    "  [FILE] t:\\statCarry.dat  -> 0xC0000034 FAILED (win32 err=2 ERROR_FILE_NOT_FOUND)",
    "  [FILE] \\Device\\Harddisk0\\partition1\\TDATA (disp 3 opts 0x4021 from 0x000FAB1A) -> 0x00000000",
    "[GPU] surface 0x00574000 pitch 2560 clip 640x480+0+0 clears 32314 | 277403678 unhandled methods (441 distinct)",
    "  [CONTIG] t=4.7s alloc 0x805B4000 8 KB: in use 48852 KB, peak 48852 KB, high-water 59392 KB (allocs=7 frees=0)",
]


def fps_lines(values, win=10.0):
    return [FPS.format(fps=v, win=win, vf=0) for v in values]


def healthy(n=6, fps=60.0):
    return BOOT + fps_lines([fps] * n)


CRASH = [
    "[CRASH] Access violation at RIP=0x7FFE6FAE1FEB, fault addr=0xC9 (read)",
    "  Xbox regs: eax=0x00000000 ecx=0x00000000 edx=0x00000000 esp=0x00000000",
    "  Xbox VA of fault: 0xFFFF00C9",
    "next top-level line ends the context",
]
STACK_OVERFLOW = ["[CRASH] STACK OVERFLOW thread 36480 RIP=00007FF784768C52 RSP=000000B03990A000 exe=00007FF7836A0000"]
BUGCHECK = ["  [KERNEL] *** KeBugCheck: code=0x0000000A ***", "[EXIT] KeBugCheck 0x0000000A"]
BUGCHECK_EX = ["  [KERNEL] *** KeBugCheckEx: code=0x0000001E (0x1, 0x2, 0x3, 0x4) ***"]
ICALL = ["[ICALL] target 0xCCCCCCC0 is not code -- skipped 10 time(s) (null or wild function pointer, at call #638253)",
         "[ICALL]   guest ra: 0010F2A1 000FE1E3"]
WATCHDOG = ["[WATCHDOG] no exit after 300s; guest esp=0x00F7FCD8"]
OPEN_LOOP = ["  [FILE] d:\\data\\sounds\\xmu0_6.xib (disp 1 opts 0x48 from 0x000F883C) -> 0x00000000"] * 500
UNKNOWN_UNIMPL = ["[UNIMPL] untranslated instruction REACHED: `ljmp` at 0x001D8050 (a no-op; set RECOMP_UNIMPL_TRAP=1 to stop here)"]
NEW_FAILED_OPEN = ["  [FILE] d:\\data\\levels\\missing.dat  -> 0xC0000034 FAILED (win32 err=2 ERROR_FILE_NOT_FOUND)"]
UNDERRUN = ["[SDL2] underrun x3", "[AUDIO-HOST] wav=1 played=1 starves=5 starved_ms=1.0 pending_ms=0"]
