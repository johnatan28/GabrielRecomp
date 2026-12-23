/**
 * GabrielRecomp - Van Helsing (Xbox) - Recompiled Game Entry Point
 *
 * This is the Windows executable that hosts the recompiled game code.
 * It performs the following initialization sequence:
 *
 * 1. Load the original XBE file from disk
 * 2. Initialize the Xbox memory layout (map data sections to original VAs)
 * 3. Initialize the Xbox kernel replacement layer
 * 4. Initialize the kernel bridge (thunk table in Xbox memory)
 * 5. Set up game file paths for I/O redirection
 * 6. Initialize the stack pointer
 * 7. Install VEH crash handler for diagnostics
 * 8. Call the game's original entry point (recompiled)
 *
 * Customize this file for your game:
 *   - Set YOUR_GAME_ENTRY_POINT to the XBE entry point address
 *   - Set YOUR_GAME_XBE_PATH to where the XBE file lives
 *   - Set YOUR_GAME_DIR to the game data directory
 *   - Add any CRT global pre-initialization your game needs
 *   - Customize the VEH handler for game-specific crash diagnosis
 *
 * XBE Details (fill in from xbe_parser output):
 *   Title:       Van Helsing (VU-041, XDK 5788)
 *   Title ID:    0x56550029
 *   Base addr:   0x00010000
 *   Entry point: 0x000F9F6F
 *   Code size:   ~1256 KB (.text) + D3D, XMV, D3DX, XGRPH, DSOUND, XPP
 *   Sections:    13 (.text D3D XMV D3DX XGRPH DSOUND XPP .rdata .data DOLBY $$XTIMAGE $$XSIMAGE .XTLID)
 *   Kernel imports: 159
 */

#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

/* xboxrecomp runtime headers */
#include <xbox/xboxrecomp.h>
#include <shellapi.h>
#include "vh_launch.h"
#include "vh_widescreen.h"

/* Defined by the generated recomp_dispatch.c. */
int recomp_dispatch_init(void);

/*
 * If xboxrecomp.h is not an umbrella header in your setup, include
 * the individual headers directly:
 *
 * #include "kernel.h"
 * #include "xbox_memory_layout.h"
 * #include "d3d8_xbox.h"
 * #include "dsound_xbox.h"
 * #include "xinput_xbox.h"
 */

/* ── Global register state (defined in xbox_memory_layout.c) ── */

/* RECOMP_TLS is not optional here. The runtime defines these thread-local, and
 * a plain `extern` referencing a __declspec(thread) variable does not resolve
 * to the calling thread's copy -- it resolves to the image's TLS template. The
 * host side then writes g_esp somewhere the generated code never reads, so the
 * guest starts with every register at zero and faults immediately, having
 * apparently ignored the setup that visibly ran. */
extern RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
extern RECOMP_TLS uint32_t g_ebx, g_esi, g_edi;
extern RECOMP_TLS uint32_t g_seh_ebp;
/* x87 and SSE state. Global for the same reason the volatile GPRs are: one
 * guest routine can lift to several C functions, so a value written in one
 * body is read in the next. Defined in xbox_memory_layout.c like the rest of
 * the register file. */
extern RECOMP_TLS double g_fp_stack[8];
extern RECOMP_TLS int g_fp_top;
extern RECOMP_TLS uint16_t g_fp_control_word;
extern RECOMP_TLS uint32_t g_mxcsr;
extern RECOMP_TLS int g_fp_cmp;
extern RECOMP_TLS RecompXmm g_xmm0, g_xmm1, g_xmm2, g_xmm3;
extern RECOMP_TLS RecompXmm g_xmm4, g_xmm5, g_xmm6, g_xmm7;
extern ptrdiff_t g_xbox_mem_offset;
static const VhWideLayout *s_wide;

int vh_native_widescreen_active(void)
{
    return s_wide && vh_wide_active(xbox_GetMemoryBase(), s_wide);
}

static void vh_enable_native_widescreen(void)
{
    const char *aspect = getenv("VH_ASPECT"), *renderer = getenv("VH_RENDERER"),
               *present = getenv("VH_PRESENT");
    uint8_t *guest;
    const VhWideLayout *layout;
    if (!aspect || _stricmp(aspect, "native")) return;
    if ((renderer && !strcmp(renderer, "cpu")) || (present && !strcmp(present, "toolkit")) ||
        getenv("VH_NULL_BACKEND")) {
        fprintf(stderr, "[LAUNCH] Native widescreen requires the D3D11 presenter; leaving original aspect\n");
        return;
    }
    guest = xbox_GetMemoryBase();
    /* Only known static image pages are inspected, prior to guest execution. */
    layout = vh_wide_identify(guest, 0x240000u);
    if (vh_wide_apply(guest, 0x240000u, layout)) {
        s_wide = layout;
        fprintf(stderr, "[LAUNCH] Native 16:9 enabled (experimental)\n");
    } else {
        fprintf(stderr, "[LAUNCH] Native 16:9 layout not verified; leaving original aspect\n");
    }
}

/* ── XBE Constants ─────────────────────────────────────────── */

/*
 * TODO: Set these from your xbe_parser output.
 * Run: py -3 -m tools.xbe_parser game/default.xbe
 */
#ifdef VH_PROFILE_EU_AU
#define YOUR_GAME_ENTRY_POINT   0x000FA2AF
#define VH_D3D_DEVICE_PTR       0x0016C1F8u
#define VH_SCOREBOARD_ITEM      0x000BC380u
#else
#define YOUR_GAME_ENTRY_POINT   0x000F9F6F
#define VH_D3D_DEVICE_PTR       0x0016BE78u
#define VH_SCOREBOARD_ITEM      0x000BC0A0u
#endif
#define YOUR_GAME_XBE_PATH      "game\\default.xbe"
#define YOUR_GAME_DIR            "game"
#define YOUR_GAME_XBE_PATH_W    L"game\\default.xbe"

/* ── Van Helsing: XDK D3D GPU semaphore ────────────────────────────────
 *
 * XDK 5788 D3D keeps its device as a static object; the pointer to it is at
 * 0x0016BE78 (device at 0x0016BE80). device+0x2C is the newest fence D3D has
 * issued, device+0x30 points at the GPU semaphore in contiguous memory
 * (0x80001000 on boot). D3D_BlockOnTime (sub_00152F00, tail loop at
 * 0x00153037) spins until *semaphore catches up with the fence it waits for.
 *
 * Only the GPU writes that word, via BACK_END_WRITE_SEMAPHORE_RELEASE
 * (0x1D70), so the pushbuffer executor must know where it lives. D3D can
 * rewrite device+0x30 on reset, so keep re-reading it.
 * See tools/xboxrecomp/docs/technical/d3d8ltcg-device-context.md. */
#define VH_D3D_SEM_PTR_OFF 0x30u

extern void nv2a_pb_set_semaphore_target(uint32_t guest_va);

/* ── Van Helsing: D3D software methods (GPU "wake me" interrupt) ────────
 *
 * On the console a NO_OPERATION with a value traps to the graphics interrupt;
 * the miniport's handler (sub_00156AD0 -> sub_00156860) switches on
 * (param & 0x1F), jump table at 0x00156A94. Software method 5 (0x001569E3)
 * is KeSetEvent(miniport + 0x1A4): D3D_BlockOnTime patches it into the
 * pushbuffer at the fence it waits for and sleeps on that event
 * (0x00153048 loop, event 0x0016DC4C). The miniport lives inside the device
 * at device + 0x1C28 (0x0016DAA8, the ISR context from KeConnectInterrupt).
 *
 * Needed with RECOMP_PB_WALK=dma (which makes D3D take that path) and
 * RECOMP_TITLE_KEVENTS=1 (the event is a static KEVENT D3D built itself).
 * Method 1 (swap) stays with the toolkit's flip hold. */
#define VH_MINIPORT_OFF   0x1C28u
#define VH_SWM_EVENT_OFF  0x1A4u

extern void nv2a_pb_set_sw_method_hook(void (*fn)(uint32_t, uint32_t));
extern void xbox_GuestKeSetEvent(uint32_t guest_va);

static void vh_sw_method(uint32_t subch, uint32_t param)
{
    static uint32_t seen;
    uint32_t sel = param & 0x1Fu;
    uint32_t dev = *(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + VH_D3D_DEVICE_PTR);

    if (sel < 32 && !(seen & (1u << sel))) {
        seen |= 1u << sel;
        fprintf(stderr, "[SWM] first software method %u (param 0x%08X, subch %u)\n",
                sel, param, subch);
    }
    if (sel == 5 && dev)
        xbox_GuestKeSetEvent(dev + VH_MINIPORT_OFF + VH_SWM_EVENT_OFF);
}

/* Profiling aid: VH_NULL_BACKEND=1 registers a back end that draws nothing,
 * so the frame rate shows what the guest CPU + vertex work cost without the
 * CPU rasteriser. Not a renderer. */
#include "nv2a_backend.h"
static void vh_null_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                          uint32_t f, uint32_t argb, uint32_t zs)
{ (void)s; (void)rs; (void)f; (void)argb; (void)zs; }
static void vh_null_draw(const Nv2aSurface *s, const Nv2aBatch *b) { (void)s; (void)b; }
static void vh_null_flip(void) {}
static const Nv2aBackend vh_null_backend = { vh_null_clear, vh_null_draw, vh_null_flip };

static DWORD WINAPI vh_semaphore_watch(LPVOID unused)
{
    uint32_t last = 0, dev = 0;
    unsigned tick = 0;
    int diag = getenv("VH_DIAG") != NULL;
    (void)unused;
    for (;;) {
        volatile uint32_t *pdev = (volatile uint32_t *)
            ((uintptr_t)g_xbox_mem_offset + VH_D3D_DEVICE_PTR);
        dev = *pdev;
        if (dev >= 0x10000u && dev < 0x04000000u) {
            uint32_t sem = *(volatile uint32_t *)
                ((uintptr_t)g_xbox_mem_offset + dev + VH_D3D_SEM_PTR_OFF);
            if (sem && sem != last && (sem & 3u) == 0) {
                nv2a_pb_set_semaphore_target(sem);
                fprintf(stderr, "[D3D] GPU semaphore at 0x%08X (device 0x%08X)\n",
                        sem, dev);
                last = sem;
            }
        }
        if (diag && last && ++tick % 2000 == 0) {
            uint32_t semv = *(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + last);
            uint32_t latch = *(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + 0xFD400B10u);
            uint32_t fence = *(volatile uint32_t *)((uintptr_t)g_xbox_mem_offset + dev + 0x2Cu);
            fprintf(stderr, "[VHDIAG] fence(dev+2C)=%u sem=%u latch400B10=%08X (sem<<2^latch)&7C=%02X\n",
                    fence, semv, latch, ((semv << 2) ^ latch) & 0x7Cu);
        }
        Sleep(1);
    }
    return 0;
}

/* ── Forward declarations ──────────────────────────────────── */

static BOOL load_xbe(const wchar_t *path, void **out_data, size_t *out_size);

/* Recompiled entry point (generated by recomp pipeline) */
extern void xbe_entry_point(void);

/* ── VEH crash handler ─────────────────────────────────────── */

/*
 * Vectored Exception Handler for crash diagnostics.
 *
 * When the recompiled game hits an access violation, this handler prints
 * the faulting address, all Xbox register values, and a native stack trace.
 * This is your primary debugging tool during bring-up.
 *
 * Customize this for your game:
 *   - Add game-specific address checks (GPU register probes, etc.)
 *   - Add dumps of game-specific globals (heap handles, state flags)
 *   - Add SEH simulation if your game uses __try/__except
 */
/* Name the guest function a fault happened in, and recover the call chain.
 *
 * Recompiled code faults as ordinary native code, so the exception record
 * carries a host RIP and nothing else -- there is no guest program counter to
 * report, and the host address changes every build. Two things recover the
 * guest view:
 *
 *   - every generated function is a real symbol in the image (sub_005A03C0
 *     and so on), so the linker's PDB already maps host address back to guest
 *     function. dbghelp turns an anonymous RIP into that name.
 *
 *   - every lifted call pushes its guest return address onto the guest stack
 *     before jumping, so the stack still holds the chain. Scanning up from esp
 *     for values inside the code sections recovers it.
 *
 * ponytail: the stack scan is a scan, not a frame walk -- these are FPO frames
 * with no reliable ebp chain, so there is nothing to walk. It over-reports,
 * since addresses from returned-from calls linger below esp, but naming the
 * guest function is the whole question at a fault.
 *
 * Requires linking dbghelp and keeping the .pdb beside the .exe.
 */
static void print_guest_context(void *rip)
{
    /* SYMBOL_INFO is variable-length: the name is written past the struct, so
     * it must be over-allocated with MaxNameLen set to the slack. */
    char buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO *sym = (SYMBOL_INFO *)buf;
    DWORD64 disp = 0;

    memset(buf, 0, sizeof(buf));
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    if (SymFromAddr(GetCurrentProcess(), (DWORD64)(uintptr_t)rip, &disp, sym))
        fprintf(stderr, "  in %s+0x%llX\n",
                sym->Name, (unsigned long long)disp);

    if (g_xbox_mem_offset && g_esp) {
        const uint32_t *sp =
            (const uint32_t *)((uintptr_t)g_xbox_mem_offset + g_esp);
        int shown = 0, i;
        fprintf(stderr, "  guest stack (return addresses, innermost first):\n");
        for (i = 0; i < 256 && shown < 24; i++) {
            uint32_t v = sp[i];
            if (v > g_xbox_code_lo && v < g_xbox_code_hi) {
                fprintf(stderr, "    [esp+%-4d] 0x%08X\n", i * 4, v);
                shown++;
            }
        }
        /* When the frame is gone, say so, and fall back on what is left.
         *
         * A fault inside a block copy leaves no return address in range: the
         * copy is a host memmove and its caller's frame is further up than
         * this reaches. Worse, a copy that ran past its buffer overwrites the
         * stack itself, so the list comes out empty exactly when it is most
         * needed -- and an empty list under a promising heading reads like
         * "nothing to see" rather than "the evidence is destroyed". */
        if (!shown)
            fprintf(stderr, "    (no return addresses in range)\n");

        /* Everything below only pays for itself when the scan came back
         * empty. A crash where the chain was recovered already says what
         * happened, and burying that under another twenty lines makes the
         * common report worse to read. */
        if (!shown) {
            uint32_t k;

            /* The indirect-call history, which the stack cannot overwrite.
             * recomp_manual.c prints this too, but only from
             * recomp_icall_fail_log -- a page fault inside a block copy
             * never reaches that path, and this is the same information by
             * the route the fault actually took.
             *
             * Declared here rather than included: main.c does not pull in
             * recomp_types.h, and recomp_manual.c spells it the same way. */
            extern volatile uint32_t g_icall_trace[16];
            extern volatile uint32_t g_icall_trace_idx;

            fprintf(stderr, "  recent ICALL targets:");
            for (k = 0; k < 16; k++)
                fprintf(stderr, " %08X",
                        g_icall_trace[(g_icall_trace_idx + k) & 15]);
            fprintf(stderr, "\n");

            /* The frame unfiltered. The pointers and lengths handed to
             * whatever faulted live here and look nothing like code, so the
             * filter above drops exactly what is wanted. On the crash this
             * was written for, one of these words was the end of the mapped
             * RAM mirror -- which is what identified the fault as a copy
             * running off its buffer rather than a stray pointer. */
            for (i = 0; i < 20; i++)
                fprintf(stderr, "    raw[esp+%-4d] 0x%08X\n", i * 4, sp[i]);
        }
    }
}

/* The emulated APU.
 *
 * Two entry points that had no callers anywhere in the tree. apu_mmio_hook.c
 * documents apu_hook_handle_mmio as "called from VEH in main.c" and no main.c
 * called it; apu_decode_and_handle's first line is `if (!g_apu_state) return
 * false` and nothing assigned g_apu_state. So with RECOMP_AC97_READY set the
 * APU's registers were unmapped to be trapped, and every trap was then
 * declined and surfaced as an access violation on the first register
 * DirectSound touched. The VEH below now reaches apu_hook_handle_mmio
 * through the toolkit's xbox_VehMmioFault.
 *
 * Declared rather than included so this does not depend on src/apu being on
 * the include path. */
typedef struct MCPXAPUState MCPXAPUState;
extern MCPXAPUState *mcpx_apu_init_standalone(uint8_t *ram_ptr);
extern MCPXAPUState *g_apu_state;

/* Stack overflows used to end the process without a word: the handler
 * below had no stack left to run on. Threads that start in this executable
 * (guest and toolkit threads) reserve room for it -- a TLS callback runs on
 * each thread's start, whoever created it; driver threads keep their own
 * small stacks untouched. The report itself is minimal (no CRT, no dbghelp)
 * so it fits in what is left on any thread: thread id, RIP, RSP and raw
 * return addresses, resolved offline against the PDB. */
typedef LONG (NTAPI *vh_ntqit_fn)(HANDLE, int, PVOID, ULONG, PULONG);

static void NTAPI vh_tls_callback(PVOID h, DWORD reason, PVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH || reason == DLL_THREAD_ATTACH) {
        static vh_ntqit_fn q;
        ULONG_PTR start = 0;
        uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
        if (!q)
            q = (vh_ntqit_fn)(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
        if (q)
            q(GetCurrentThread(), 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, NULL);
        if (reason == DLL_PROCESS_ATTACH
            || (start >= base && start < base + nt->OptionalHeader.SizeOfImage)) {
            ULONG guarantee = 32 * 1024;
            SetThreadStackGuarantee(&guarantee);
        }
    }
    (void)h;
}
#pragma comment(linker, "/INCLUDE:_tls_used")
#pragma comment(linker, "/INCLUDE:vh_tls_callback_ptr")
#pragma const_seg(".CRT$XLB")
extern const PIMAGE_TLS_CALLBACK vh_tls_callback_ptr;
const PIMAGE_TLS_CALLBACK vh_tls_callback_ptr = vh_tls_callback;
#pragma const_seg()

static void report_stack_overflow(PEXCEPTION_POINTERS ep)
{
    void *frames[48];
    char line[96];
    USHORT n, i;
    DWORD w;
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    int len = wsprintfA(line, "[CRASH] STACK OVERFLOW thread %lu RIP=%p RSP=%p exe=%p\r\n",
                        GetCurrentThreadId(), (void *)ep->ContextRecord->Rip,
                        (void *)ep->ContextRecord->Rsp, (void *)GetModuleHandleA(NULL));
    WriteFile(err, line, (DWORD)len, &w, NULL);
    n = RtlCaptureStackBackTrace(0, 48, frames, NULL);
    for (i = 0; i < n; i++) {
        len = wsprintfA(line, "  #%02u %p\r\n", i, frames[i]);
        WriteFile(err, line, (DWORD)len, &w, NULL);
    }
}

/* RECOMP_WATCH=<guest va, hex>: a hardware write watchpoint on four bytes of
 * guest memory, armed on every thread of the process (a watcher thread arms
 * new ones as they appear). Each write prints the new value, the host
 * function that stored it (the lifted sub_XXXXXXXX, or a kernel bridge) and
 * the guest return addresses. Van Helsing's sound library free() pointer at
 * 0x232798 turned into 0xCCCCCCC0 three seconds into every boot. */
static uintptr_t s_watch_host;
static DWORD t_start;
static volatile LONG s_watch_hits;

static void watch_arm_all(void)
{
    static DWORD armed[256];
    static int narmed;
    DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    if (snap == INVALID_HANDLE_VALUE) return;
    te.dwSize = sizeof te;
    if (Thread32First(snap, &te)) do {
        int i, seen = 0;
        HANDLE th;
        CONTEXT c;
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        for (i = 0; i < narmed; i++) if (armed[i] == te.th32ThreadID) { seen = 1; break; }
        /* re-check armed threads too: a context restore can clear DR7 */
        if (!seen && narmed >= 256) continue;
        th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT,
                        FALSE, te.th32ThreadID);
        if (!th) continue;
        if (SuspendThread(th) != (DWORD)-1) {
            memset(&c, 0, sizeof c);
            c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(th, &c) && !(seen && c.Dr0 == s_watch_host && (c.Dr7 & 1))) {
                if (seen) { static int rearm; if (rearm++ < 5) fprintf(stderr, "[WATCH] re-armed tid %lu\n", te.th32ThreadID); }
                c.Dr0 = s_watch_host;
                c.Dr7 = (c.Dr7 & ~0x000F0003ull) | 1ull | (1ull << 16) | (3ull << 18);
                if (SetThreadContext(th, &c) && !seen) armed[narmed++] = te.th32ThreadID;
            }
            ResumeThread(th);
        }
        CloseHandle(th);
    } while (Thread32Next(snap, &te));
    CloseHandle(snap);
}

static DWORD WINAPI watch_thread(LPVOID p)
{
    (void)p;
    for (;;) { watch_arm_all(); Sleep(15); }
    return 0;
}

static void watch_start(void)
{
    const char *e = getenv("RECOMP_WATCH");
    uint32_t va;
    if (!e || !*e) return;
    va = (uint32_t)strtoul(e, NULL, 16);
    t_start = GetTickCount();
    s_watch_host = (uintptr_t)g_xbox_mem_offset + va;
    fprintf(stderr, "[WATCH] write watchpoint on guest 0x%08X (host %p)\n", va, (void *)s_watch_host);
    watch_arm_all();
    CloseHandle(CreateThread(NULL, 0, watch_thread, NULL, 0, NULL));
}

static void watch_report(PEXCEPTION_POINTERS ep)
{
    char buf[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO *sym = (SYMBOL_INFO *)buf;
    DWORD64 disp = 0;
    static DWORD after = (DWORD)-1;
    static uint64_t seen[256];
    static int nseen;
    LONG n;
    int i, shown = 0;
    uint64_t key;
    if (after == (DWORD)-1) {
        const char *e = getenv("RECOMP_WATCH_AFTER_MS");
        after = e ? (DWORD)strtoul(e, NULL, 10) : 0;
    }
    if (GetTickCount() - t_start < after) return;
    {   /* RECOMP_WATCH_CHANGES: only writes that change the value */
        static uint32_t lastv; static int have;
        uint32_t v = *(volatile uint32_t *)s_watch_host;
        if (getenv("RECOMP_WATCH_CHANGES") && have && v == lastv) return;
        lastv = v; have = 1;
    }
    /* each distinct writer (host RIP + first guest return address) once */
    key = (uint64_t)ep->ContextRecord->Rip;
    if (g_esp) {
        const uint32_t *sp0 = (const uint32_t *)((uintptr_t)g_xbox_mem_offset + g_esp);
        for (i = 0; i < 64; i++)
            if (sp0[i] > g_xbox_code_lo && sp0[i] < g_xbox_code_hi) { key ^= (uint64_t)sp0[i] << 40; break; }
    }
    if (!getenv("RECOMP_WATCH_ALL"))
        for (i = 0; i < nseen; i++) if (seen[i] == key) return;
    if (nseen < 256) seen[nseen++] = key;
    n = InterlockedIncrement(&s_watch_hits);
    if (n > 200) return;
    memset(buf, 0, sizeof buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    fprintf(stderr, "[WATCH] #%ld t=%lu ms tid %lu wrote %08X", n, GetTickCount() - t_start, GetCurrentThreadId(),
            *(volatile uint32_t *)s_watch_host);
    if (SymFromAddr(GetCurrentProcess(), (DWORD64)ep->ContextRecord->Rip, &disp, sym))
        fprintf(stderr, " in %s+0x%llX", sym->Name, (unsigned long long)disp);
    fprintf(stderr, " | guest ra:");
    if (g_esp) {
        const uint32_t *sp = (const uint32_t *)((uintptr_t)g_xbox_mem_offset + g_esp);
        for (i = 0; i < 128 && shown < 12; i++)
            if (sp[i] > g_xbox_code_lo && sp[i] < g_xbox_code_hi) {
                fprintf(stderr, " %08X", sp[i]);
                shown++;
            }
    }
    fprintf(stderr, "\n");
    {   /* the host call chain too: a bridge or memcpy has no guest frame */
        void *fr[8];
        USHORT k, nf = RtlCaptureStackBackTrace(1, 8, fr, NULL);
        fprintf(stderr, "[WATCH]    host:");
        for (k = 0; k < nf; k++) {
            disp = 0;
            if (SymFromAddr(GetCurrentProcess(), (DWORD64)(uintptr_t)fr[k], &disp, sym))
                fprintf(stderr, " %s+0x%llX", sym->Name, (unsigned long long)disp);
            else
                fprintf(stderr, " %p", fr[k]);
        }
        fprintf(stderr, "\n");
    }
    fflush(stderr);
}

static LONG CALLBACK veh_handler(PEXCEPTION_POINTERS ep)
{
    if (s_watch_host && ep->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP &&
        (ep->ContextRecord->Dr6 & 1)) {
        watch_report(ep);
        ep->ContextRecord->Dr6 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW) {
        static volatile LONG once;
        if (InterlockedExchange(&once, 1) == 0)
            report_stack_overflow(ep);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        uintptr_t fault_addr = ep->ExceptionRecord->ExceptionInformation[1];

        /*
         * GPU register probe at 0xFD000000 range.
         * Some games probe NV2A registers directly. On real hardware this
         * returns GPU state; here we just skip the instruction.
         * TODO: Implement mini x86-64 decoder for instruction skipping,
         * or connect to the xbox_nv2a library for proper handling.
         */
        if (fault_addr >= 0xFD000000 && fault_addr < 0xFE000000) {
            return EXCEPTION_CONTINUE_SEARCH;
        }

        /* Trapped hardware registers (APU, USB OHCI) -> their models.
         *
         * The other half of RECOMP_AC97_READY: reporting the codec ready is
         * what lets DirectSoundCreate past its first gate, and from there it
         * drives the APU directly, so the registers have to fault to be seen.
         * "Handled" means the access was decoded and the instruction stepped
         * over, so execution resumes instead of unwinding. */
        if (xbox_VehMmioFault(ep))
            return EXCEPTION_CONTINUE_EXECUTION;

        fprintf(stderr, "[CRASH] Access violation at RIP=0x%llX, fault addr=0x%llX (%s)\n",
            (unsigned long long)ep->ContextRecord->Rip,
            (unsigned long long)fault_addr,
            ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read");
        fflush(stderr);                 /* in case printing the rest faults too */
        fprintf(stderr, "  Xbox regs: eax=0x%08X ecx=0x%08X edx=0x%08X esp=0x%08X\n",
            g_eax, g_ecx, g_edx, g_esp);
        fprintf(stderr, "  Xbox regs: ebx=0x%08X esi=0x%08X edi=0x%08X\n",
            g_ebx, g_esi, g_edi);
        fprintf(stderr, "  Xbox VA of fault: 0x%08X\n",
            (uint32_t)(fault_addr - (uintptr_t)g_xbox_mem_offset));
        print_guest_context((void *)ep->ContextRecord->Rip);

        /*
         * TODO: Add game-specific diagnostics here. Examples:
         *
         * Dump CRT heap handle:
         *   uint32_t heap = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + HEAP_HANDLE_VA);
         *   fprintf(stderr, "  CRT heap handle: 0x%08X\n", heap);
         *
         * Dump game state:
         *   uint32_t state = *(uint32_t *)((uint8_t *)g_xbox_mem_offset + GAME_STATE_VA);
         *   fprintf(stderr, "  Game state: %u\n", state);
         */

        /* Print native stack return addresses for debugging */
        {
            uintptr_t *sp = (uintptr_t *)ep->ContextRecord->Rsp;
            fprintf(stderr, "  Native stack (first 8 return addrs):\n");
            for (int i = 0; i < 64 && sp[i]; i++) {
                if (sp[i] >= 0x140000000ULL && sp[i] < 0x150000000ULL) {
                    fprintf(stderr, "    [%d] 0x%llX\n", i, (unsigned long long)sp[i]);
                }
            }
        }
        fflush(stderr);
    }

    return EXCEPTION_CONTINUE_SEARCH;
}

/* ── launch defaults ───────────────────────────────────────── */

/* Double-clicking build\Release\GabrielRecomp.exe starts it in build\Release
 * with none of the bring-up switches set. So: if game\default.xbe is not in
 * the working directory, look for it next to the exe and up to three folders
 * above it, and run from there; and if the caller set none of the switches
 * (RECOMP_PB_EXEC unset), apply the ones scripts\run-dev.bat sets. Anything
 * already in the environment wins. VH_NO_DEFAULTS=1 turns both off. */
static void vh_setenv_default(const char *name, const char *value)
{
    if (!getenv(name))
        _putenv_s(name, value);
}

/* The log. The C runtime writes an unbuffered stream that is not a console one character at a time: the executor's
 * ten-second report (88 lines, 8000 WriteFile calls) held the renderer for 35 ms -- a dropped frame every ten seconds
 * (VH-008) -- and each line a title thread logged cost it a good part of a millisecond. So both streams are buffered and a
 * thread of their own writes them out. ExitProcess and _exit flush them; the crash handler and the window's close, which
 * ends in TerminateProcess, flush explicitly, so the tail of the log is never lost. */
#define VH_LOG_FLUSH_MS 50

static DWORD WINAPI vh_log_thread(LPVOID p)
{
    (void)p;
    for (;;) {
        Sleep(VH_LOG_FLUSH_MS);
        fflush(stdout);
        fflush(stderr);
    }
    return 0;
}

static void vh_log_buffer(FILE *f)
{
    setvbuf(f, NULL, _IOFBF, 1 << 16);
}

/* Above normal, unless the player chose another class. The thread that feeds the GPU hardly ever sleeps, so on a PC with
 * every core busy Windows made it wait whole time slices behind the other programs: in the lab, with 16 busy processes on
 * 16 logical cores and the window in the background, 3.7 fps at normal against 59.3 (VH-008). VH_PRIORITY=normal leaves
 * the class alone. */
static void vh_raise_priority(void)
{
    const char *e = getenv("VH_PRIORITY");

    if (e && !strcmp(e, "normal"))
        return;
    if (GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS
        && !SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS))
        fprintf(stderr, "[BOOT] SetPriorityClass failed (%lu)\n", GetLastError());
}

/* launcher: 1 when started with --game/--data. The game folder is then
 * absolute and the working directory is <data>\logs (vh_setup_data_dir), so
 * neither the exe-relative game probe nor the logs\ prefix apply. */
static void vh_launch_defaults(int launcher)
{
    static const char *const defaults[][2] = {
        { "RECOMP_PB_EXEC", "1" },       { "RECOMP_PB_WALK", "dma" },
        { "RECOMP_TITLE_KEVENTS", "1" }, { "RECOMP_VBLANK", "paced" },
        { "RECOMP_AC97_READY", "1" },    { "RECOMP_USB", "1" },
        { "RECOMP_ASYNC_IO", "1" },      { "RECOMP_FB_WINDOW", "1" },
        { "RECOMP_KEYBOARD", "1" },
    };
    char dir[MAX_PATH], probe[MAX_PATH + 32];
    DWORD attr;
    int up, plain;
    size_t i;

    if (getenv("VH_NO_DEFAULTS"))
        return;
    attr = launcher ? 0 : GetFileAttributesA(YOUR_GAME_XBE_PATH);
    if (attr == INVALID_FILE_ATTRIBUTES
        && GetModuleFileNameA(NULL, dir, sizeof dir) && strrchr(dir, '\\')) {
        *strrchr(dir, '\\') = 0;                       /* the exe's folder */
        for (up = 0; up < 4; up++) {
            snprintf(probe, sizeof probe, "%s\\%s", dir, YOUR_GAME_XBE_PATH);
            if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
                SetCurrentDirectoryA(dir);
                break;
            }
            if (!strrchr(dir, '\\'))
                break;
            *strrchr(dir, '\\') = 0;
        }
    }
    /* Correctness, not bring-up, so on whatever else is set:
     *  - contiguous memory kept off the image's physical pages, as the
     *    console's kernel does. Otherwise the USB controller's HCCA landed at
     *    physical 0x102000, the OHCI model resolved that to the image, read
     *    code bytes as endpoint pointers and wrote through them into .data --
     *    the sound library's free() pointer became 0xCCCCCCC0 at every boot;
     *  - one guest thread running guest code at a time (the console has one
     *    CPU; the sound thread and the game raced without it). */
    vh_setenv_default("RECOMP_CONTIG_AVOID_IMAGE", "1");
    vh_setenv_default("RECOMP_GUEST_LOCK", "1");
    /*  - interrupts and deferred routines (DPCs) kept out of a thread's raised-IRQL regions, as the one CPU keeps them.
     *    DirectSound counts who is walking its voice lists there with a plain inc and dec. A DPC beside the game's thread
     *    lost one of them, no voice that ended was ever freed again, and the game waited for one for ever: the picture
     *    stopped, the music went on (VH-016). RECOMP_DISPATCH_GATE=0 puts the race back. */
    vh_setenv_default("RECOMP_DISPATCH_GATE", "1");
    /*  - the two threads that make the 60 Hz vblank at time-critical priority. At normal a busy PC woke them late, and the
     *    vblank slipped with them (VH-008). RECOMP_VBLANK_PRIO=0 puts them back. */
    vh_setenv_default("RECOMP_VBLANK_PRIO", "15");
    /*  - the thread that makes the sound at the same priority. It has a few milliseconds of sound in hand, and at normal a busy
     *    PC woke it later than that: a click each time (VH-008). RECOMP_APU_PRIO=0 puts it back. */
    vh_setenv_default("RECOMP_APU_PRIO", "15");
    /*  - triangle strips whose triangles all wind the same way, as the console
     *    draws them: the renderer culls by winding (VH-010). */
    vh_setenv_default("RECOMP_STRIP_ALT_WINDING", "1");
    /*  - the stereo mix of the 32 mix bins. On the console the game's own DSP programs make it (data/xbxDSP1.bin and the
     *    XBE's encoder); the toolkit's DSP is a stub, so these are their gains, measured by running both programs on a test
     *    signal in each bin. The music and the ambience (11-14) leave the console twice as loud as they came out of the
     *    plain sum (VH-001), and the 3D sounds (x: 6-9) go through a crosstalk canceller that also adds bass (VH-009). */
    vh_setenv_default("RECOMP_APU_MIXDOWN",
                      "0:1:0,1:0:1,2:.7071:.7071,4:.7071:0,5:0:.7071,x6:1:0,x7:0:1,x8:.7071:0,x9:0:.7071,11:2:0,12:0:2,"
                      "13:1.4142:0,14:0:1.4142,15:1.4142:1.4142,x16:1:0,x17:0:1,x18:.7071:0,x19:0:.7071");
    vh_setenv_default("RECOMP_APU_XTALK", "-0.05854:0.92404:11");
    plain = getenv("RECOMP_PB_EXEC") == NULL;
    if (!plain)
        return;
    for (i = 0; i < sizeof defaults / sizeof defaults[0]; i++)
        vh_setenv_default(defaults[i][0], defaults[i][1]);
    /* Started from Explorer: no console to read, so keep the log the way
     * run-dev.bat does (logs\last-run.log). */
    {
        HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
        DWORD type = (h && h != INVALID_HANDLE_VALUE) ? GetFileType(h) : FILE_TYPE_UNKNOWN;
        if (type != FILE_TYPE_DISK && type != FILE_TYPE_PIPE) {
            const char *dir = launcher ? "." : "logs";
            char last[16], prev[16];
            snprintf(last, sizeof last, "%s\\last-run.log", dir);
            snprintf(prev, sizeof prev, "%s\\prev-run.log", dir);
            CreateDirectoryA(dir, NULL);
            CopyFileA(last, prev, FALSE);
            if (freopen(last, "w", stderr))
                vh_log_buffer(stderr);
        }
    }
}

/* Whether anyone reads our stderr, decided at start (before the log
 * redirect turns stderr into a file). */
static int g_stderr_captured;

static void vh_note_stderr(void)
{
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    DWORD type = (h && h != INVALID_HANDLE_VALUE) ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    g_stderr_captured = type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
}

/* A start error. Always on stderr; a message box only when nobody reads
 * stderr (started from Explorer). Under the harness or a launcher, a box
 * would hang the run waiting for a click. */
static void vh_start_error(const char *msg)
{
    fprintf(stderr, "GabrielRecomp: %s\n", msg);
    if (!g_stderr_captured && !getenv("RECOMPLAUNCHER"))
        MessageBoxA(NULL, msg, "GabrielRecomp", MB_ICONERROR);
}

/* ── WinMain ───────────────────────────────────────────────── */

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nCmdShow)
{
    void *xbe_data = NULL;
    size_t xbe_size = 0;
    VhArgs args;
    char arg_err[512];
    char game_dir[VH_LAUNCH_PATH_MAX * 4] = YOUR_GAME_DIR;
    wchar_t xbe_path[VH_LAUNCH_PATH_MAX + 16] = L"" YOUR_GAME_XBE_PATH_W;

    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    vh_log_buffer(stdout);
    vh_log_buffer(stderr);
    CloseHandle(CreateThread(NULL, 0, vh_log_thread, NULL, 0, NULL));
    vh_note_stderr();

    /* RecompLauncher mode (--game/--data). No arguments: original behaviour.
     * Anything malformed stops here, before a single host file is written. */
    {
        int wargc = 0;
        wchar_t **wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        int bad = !wargv || vh_parse_args(wargc, wargv, &args, arg_err, sizeof arg_err);
        if (!wargv)
            snprintf(arg_err, sizeof arg_err, "cannot read the command line");
        if (wargv)
            LocalFree(wargv);
        if (!bad && args.prepare) {
            snprintf(arg_err, sizeof arg_err,
                     "--prepare is not available yet: this build cannot build the game on this PC.");
            bad = 1;
        }
        if (!bad && args.has_data && vh_setup_data_dir(&args, arg_err, sizeof arg_err))
            bad = 1;
        if (!bad && vh_check_partition_root_env(arg_err, sizeof arg_err))
            bad = 1;
        if (!bad && args.has_game) {
            if (!WideCharToMultiByte(CP_UTF8, 0, args.game, -1, game_dir, sizeof game_dir, NULL, NULL)) {
                snprintf(arg_err, sizeof arg_err, "--game path cannot be converted");
                bad = 1;
            }
            _snwprintf_s(xbe_path, VH_LAUNCH_PATH_MAX + 16, _TRUNCATE, L"%s\\default.xbe", args.game);
        }
        if (bad) {
            vh_start_error(arg_err);
            return 2;
        }
    }

    vh_launch_defaults(args.has_game);
    vh_raise_priority();
#ifdef VH_PROFILE_EU_AU
    /* Only this profile is known to have the localized Xbox voice banks. */
    {
        const char *language = getenv("VH_GAME_LANGUAGE");
        if (language && strcmp(language, "es") == 0) {
            xbox_kernel_set_language(5);       /* XC_LANGUAGE_SPANISH */
            fprintf(stderr, "[LAUNCH] Xbox language: Spanish (Europe/Australia)\n");
        }
    }
#endif
    fprintf(stderr, "[LAUNCH] %s%s\n", vh_isolation_marker, args.has_data ? " (launcher data folder)" : "");
    printf("=== GabrielRecomp - Van Helsing (Xbox) - Static Recompilation ===\n");
    printf("Loading XBE...\n");

    /* Install VEH handler (first handler in chain) */
    /* Load symbols up front rather than from inside the handler: at fault
     * time the process is already in a bad way, and SymInitialize
     * allocates. Failure is not fatal -- the handler prints no name. */
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
    SymInitialize(GetCurrentProcess(), NULL, TRUE);
    AddVectoredExceptionHandler(1, veh_handler);

    /* Step 1: Load XBE */
    if (!load_xbe(xbe_path, &xbe_data, &xbe_size)) {
        vh_start_error(args.has_game
                       ? "Failed to load default.xbe from the --game folder."
                       : "Failed to load default.xbe.\n"
                         "Place the game files in the 'game' folder of the project\n"
                         "(next to build\\), or run scripts\\run-dev.bat from the project folder.");
        return 1;
    }
    printf("XBE loaded: %zu bytes\n", xbe_size);

    /* Step 2: Initialize Xbox memory layout */
    printf("Initializing Xbox memory layout...\n");
    if (!xbox_MemoryLayoutInit(xbe_data, xbe_size)) {
        vh_start_error("Failed to initialize Xbox memory layout.\n"
                       "The required virtual address range may be unavailable.");
        free(xbe_data);
        return 1;
    }

    g_xbox_mem_offset = xbox_GetMemoryOffset();
    printf("Xbox memory mapped. Offset: 0x%llX\n", (unsigned long long)g_xbox_mem_offset);
    vh_enable_native_widescreen();

    /* Bring up the emulated APU.
     *
     * Gated on the same variable that unmaps its registers, because the two
     * halves are useless apart: a trap with no model declines every access,
     * and a model nothing traps into never sees a register. The APU walks
     * Xbox physical RAM to find voice buffers, so it gets the guest RAM
     * base. */
    if (getenv("RECOMP_AC97_READY")) {
        g_apu_state = mcpx_apu_init_standalone((uint8_t *)xbox_GetMemoryBase());
        fprintf(stderr, "[BOOT] emulated APU %s\n",
                g_apu_state ? "up" : "FAILED to initialise");
    }

    /* Step 3: Initialize Xbox kernel */
    printf("Initializing Xbox kernel replacement...\n");
    xbox_kernel_init();

    /* Step 4: Set game directory for file I/O path translation */
    {
        extern void xbox_path_init(const char *game_dir, const char *save_dir);
        /* Opt in to a separate partition-image root; absent keeps the toolkit default. */
        xbox_path_init(game_dir, getenv("RECOMP_PARTITION_ROOT"));
    }

    /* Step 5: Initialize kernel bridge (thunk table in Xbox memory) */
    printf("Initializing kernel bridge...\n");
    xbox_kernel_bridge_init();

    /* File I/O completion APCs: deliver them on the next alertable wait, as
     * the real kernel does, instead of inline inside NtReadFile. Van Helsing
     * streams level packs (data\Mxx\*.GRP.bin) with ReadFileEx; run inline,
     * the completion fires before the streamer marks the request in flight
     * and the loading screen never ends. VH_INLINE_IO_APC=1 restores the
     * toolkit default for comparison. */
    {
        extern void xbox_SetDeferredIoApc(int on);
        xbox_SetDeferredIoApc(getenv("VH_INLINE_IO_APC") ? 0 : 1);
    }

    /* USB host controllers + pads (the title's own XAPI enumerates them).
     * Opt-in inside the toolkit: does nothing unless RECOMP_USB is set. The
     * toolkit's template never called it, so RECOMP_USB alone was inert. */
    {
        extern void xbox_OhciInit(void);
        xbox_OhciInit();
    }

    /* Step 6: Initialize stack */
    g_esp = XBOX_STACK_TOP;

    /*
     * TODO: Pre-initialize CRT globals if needed.
     *
     * Many Xbox games use the MSVC CRT. The CRT's __heap_init sets up a
     * heap descriptor at a game-specific address. You may need to
     * pre-initialize __active_heap to avoid small-block heap issues:
     *
     *   uint32_t *active_heap = (uint32_t *)((uint8_t *)g_xbox_mem_offset + ACTIVE_HEAP_VA);
     *   *active_heap = 1;  // 1 = system heap (HeapAlloc), avoids SBH init
     *
     * Find ACTIVE_HEAP_VA by searching the disassembly for __heap_init
     * or by looking for the CRT's __active_heap global in the data section.
     */

    printf("\n=== Initialization complete ===\n");
    printf("Entry point: 0x%08X\n", YOUR_GAME_ENTRY_POINT);
    printf("ESP: 0x%08X\n", g_esp);

    /* Build the flat dispatch table before the guest runs.
     *
     * Without this recomp_lookup falls back to a binary search over the
     * whole function table -- roughly log2(n) branches on *every*
     * indirect call, which for a 45,000-function C++ title is about 16
     * every time the game goes through a vtable. Half-Life 2 spent most
     * of its static initialisation inside recomp_lookup for exactly this
     * reason, and it read as a hang.
     *
     * Optional by design: if the allocation fails the search still works,
     * so a failure is worth one line and not a fatal error. */
    if (!recomp_dispatch_init())
        fprintf(stderr, "[BOOT] flat dispatch unavailable; "
                        "indirect calls will use the binary search\n");

    /* Arm the hang watchdog. Does nothing unless RECOMP_WATCHDOG_SECS is set,
     * and must be called from this thread -- the guest registers it samples are
     * thread-local, so it has to be handed the copies belonging to the thread
     * that runs guest code.
     *
     * Not optional boilerplate: without this call RECOMP_WATCHDOG_SECS is
     * silently inert, and the one diagnostic that tells a hang from slowness
     * does nothing while appearing to be set. */
    xbox_WatchdogStart();

    /* Tell the NV2A executor where D3D's GPU semaphore is (see above). */
    CreateThread(NULL, 0, vh_semaphore_watch, NULL, 0, NULL);
    nv2a_pb_set_sw_method_hook(vh_sw_method);
    /* The scoreboard item (src/recomp_manual.c), checked against the loaded
     * image first. */
    {
        extern uint32_t vh_scoreboard_item;
        static const uint8_t rest[] = { 0x84, 0xC0, 0x75, 0x0F, 0x6A, 0x01, 0xE8 };
        const uint8_t *code = (const uint8_t *)((uintptr_t)VH_SCOREBOARD_ITEM + g_xbox_mem_offset);

        if (code[0] == 0xA0 && !memcmp(code + 5, rest, sizeof rest))
            vh_scoreboard_item = VH_SCOREBOARD_ITEM;
        else
            fprintf(stderr, "[BOOT] no scoreboard item at 0x%08X: left alone\n", VH_SCOREBOARD_ITEM);
    }
    /* Renderer: Direct3D 11 by default (src/gpu/d3d11_backend.c);
     * VH_RENDERER=cpu keeps the toolkit's CPU rasteriser, VH_NULL_BACKEND=1
     * draws nothing (profiling). */
    if (getenv("VH_NULL_BACKEND")) {
        nv2a_backend_register(&vh_null_backend);
    } else {
        const char *r = getenv("VH_RENDERER");
        if (!(r && !strcmp(r, "cpu"))) {
            extern void gabriel_d3d11_backend_register(void);
            gabriel_d3d11_backend_register();
        }
    }

    /* Step 7: Call the recompiled entry point */
    printf("\nStarting game...\n");
    fflush(stdout);

    watch_start();
    xbe_entry_point();

    printf("\nGame returned. Cleaning up...\n");

    /* Cleanup */
    xbox_kernel_shutdown();
    xbox_MemoryLayoutShutdown();
    free(xbe_data);

    return 0;
}

/* ── XBE Loading ───────────────────────────────────────────── */

static BOOL load_xbe(const wchar_t *path, void **out_data, size_t *out_size)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) {
        fprintf(stderr, "Cannot open XBE: %ls\n", path);
        return FALSE;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0) {
        fclose(f);
        return FALSE;
    }

    void *data = malloc((size_t)size);
    if (!data) {
        fclose(f);
        return FALSE;
    }

    if (fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return FALSE;
    }

    fclose(f);
    *out_data = data;
    *out_size = (size_t)size;
    return TRUE;
}

/* Console entry point (for debugging -- lets you see printf output) */
int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    return WinMain(GetModuleHandle(NULL), NULL, GetCommandLineA(), SW_SHOW);
}
