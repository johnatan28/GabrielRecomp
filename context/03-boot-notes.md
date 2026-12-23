# Boot bring-up notes

## Boot 1 — 2026-11-29 (no env flags)

`build\Release\GabrielRecomp.exe` (MSVC 19.44, Release, 20.8 MB) run from the repo root.

- Memory layout: 13/13 sections loaded, kernel thunks at 0x00208E40, **159/159 kernel imports bridged, 0 stubs**.
- Entry 0x000F9F6F runs; `PsCreateSystemThreadEx` main thread (routine 0x000F9DC3).
- XAPI init: mounts `TDATA\56550029`, `UDATA\56550029` (TitleMeta/TitleImage/SaveImage), reads partition0,
  opens Partition5 (cache). `t:\$u\contentmeta.xbx` not found (expected, no content).
- Reads `d:\data\index.bin` (12,672 bytes) — the game's file index.
- Contiguous allocations (43 MB + 4 KB + 1 MB + 3.6 MB + 1.2 MB), `KeConnectInterrupt` vector 3 → GPU ISR 0x00156340.
- Hangs: watchdog shows main thread at esp 0x00F7FC60, stack frames 640×480 (D3D device creation).

## Boot 2 — `RECOMP_PB_EXEC=1 RECOMP_VBLANK=paced RECOMP_AC97_READY=1 RECOMP_FB_WINDOW=1`

- GPU clears surface 0x00104000 (640×480, 32bpp); vblanks at 60 Hz claimed by the game's ISR;
  framebuffer window opens. DPC loop (KeInsertQueueDpc/KeSetEvent) runs every vblank.
- **0 draws.** Main thread still at esp 0x00F7FC60.
- Wait located: `sub_00153210` → `sub_00152F00` (XDK D3D, pushbuffer space reservation). The tail loop at
  0x00153037 spins until `PUT - *[dev+0x30]` drops below the requested distance, i.e. it waits for the
  GPU **GET** position read through the pointer at device+0x30. Device pointer global: `[0x0016BE78]`.
  Watchdog `edx = 0x80001000`, so GET is read from RAM, not from the NV2A register aperture
  (NV2A USER PUT = GET = 0x2C7C; PFIFO PUT/GET = 0). The executor reported "0 pushbuffer calls followed".
- Next: dump `[0x16BE78]+0x2C/+0x30` at the hang (`RECOMP_PEEK`), find who is supposed to write the GET
  shadow at 0x80001000 (XDK 5788 D3D), and make the executor / NV2A model update it — rather than
  shimming the loop.

## Boot 4–16 — 2026-11-29 (semaphore, USB, deferred I/O APCs)

### Fixed: D3D GPU semaphore (logos, XMV movies and menus now run)
`src/main.c` starts `vh_semaphore_watch`: reads the device pointer at `0x0016BE78`, takes
`device+0x30` (the GPU semaphore, `0x80001000`) and hands it to the executor with
`nv2a_pb_set_semaphore_target()`. The executor then writes `0x1D70` releases there and
`D3D_BlockOnTime` (`sub_00152F00`) sees real progress. Result: VUG logo, copyright screen, Saffire
and Universal logos, and the full `gameintro.xmv` intro play correctly (XMV decoded by the lifted XDK).

### Fixed: controller
The toolkit template never calls `xbox_OhciInit()`, so `RECOMP_USB=1` was inert. `main.c` now calls it
after the kernel bridge. With `RECOMP_USB=1 RECOMP_PAD_PRESS=0x10,2500,250` (synthetic Start) the
intro is skipped, the menus are passed, a save is touched (`U:\12E19E909C1F\SaveMeta.xbx`), and the
game loads Van Helsing's model, the shaders (`.psh/.vsh`) and level **M00 `ND_R01.GRP.bin`**.

### Fixed: level streaming stuck on "LOADING..."
Level packs are read with `ReadFileEx` (APC routine = `NtUserIoApcDispatcher`). The toolkit delivered
the completion inline inside `NtReadFile`; `main.c` now calls `xbox_SetDeferredIoApc(1)` (deliver on
the next alertable wait; `VH_INLINE_IO_APC=1` reverts). Together with `RECOMP_ASYNC_IO=1` the loader
moves on to `sounds\xcn0_6.xib` streaming (301,056-byte chunks) and the executor rasterises ~300k
triangles (fixed-function, 0 textured batches) — the first 3D work.

### Open: hang after the level loads
- `RECOMP_PB_WALK=dma` is required for PGRAPH `0x400B10` (method `0x0310`/subch 5 latch); without it
  `sub_00152B60` spins (`(sem<<2 ^ latch) & 0x7C`). With it the latch matches.
- Then D3D waits on its own static KEVENT at `device+0x1DCC` (`0x0016DC4C`) via `KeWaitForSingleObject`
  (`0x00153048` loop) which returned `C0000001`; `RECOMP_TITLE_KEVENTS=1` makes it a real event.
- Still stuck: `fence(dev+0x2C) = sem + 2` forever, PUT == GET, GPU stats frozen. Next: find who should
  signal the event — D3D patches a "wake me" software method into the pushbuffer and expects the GPU
  ISR (`KeConnectInterrupt` vector 3 → `0x00156340`) → DPC → `KeSetEvent`. Check that the executor raises
  the software-method interrupt for that NOP (`RECOMP_PB_WALK=dma` doc: "delivers D3D's software-method
  interrupt") and that the last two releases are not in a segment it skipped.
- Window/dumps go black after the copyright screen in the DMA-walk runs although triangles are
  rasterised: check which surface PCRTC scans vs. the draw surface (`0x0035C000`).

### Current best flag set
`VH_DIAG=1 RECOMP_TITLE_KEVENTS=1 RECOMP_PB_EXEC=1 RECOMP_PB_WALK=dma RECOMP_VBLANK=paced
RECOMP_AC97_READY=1 RECOMP_USB=1 RECOMP_ASYNC_IO=1 RECOMP_FB_WINDOW=1 RECOMP_PAD_PRESS=0x10,2500,250`
(`VH_DIAG` prints fence / semaphore / latch every 2 s.)

## Boot 17 — 2026-11-29: **in-game** (Notre Dame, first level)

### Fixed: D3D "wake me" software method
With `RECOMP_PB_WALK=dma`, D3D_BlockOnTime patches `NO_OPERATION(5)` into the pushbuffer and sleeps on
the miniport event (`miniport + 0x1A4` = `0x0016DC4C`; miniport = device + `0x1C28` = `0x0016DAA8`).
On the console the GPU traps it to the graphics interrupt; the miniport handler (`sub_00156AD0` →
`sub_00156860`, jump table `0x00156A94` on `param & 0x1F`) does `KeSetEvent` for method 5
(`0x001569E3`). The toolkit never raised that interrupt, so:

- toolkit patch (`tools/patches/xboxrecomp-local.patch`): `nv2a_pb_set_sw_method_hook()` in the
  executor's NOP case and `xbox_GuestKeSetEvent()` in the kernel bridge;
- `src/main.c` `vh_sw_method()`: method 5 → `xbox_GuestKeSetEvent(device + 0x1C28 + 0x1A4)`.
  Methods seen: 1 (swap, flip hold), 5 (wake), 8, 9 (logged, not handled yet).

### Result (30 s Start-pulse run, frames checked)
Copyright → **title menu** (Continue / New Game / Load Game / Options / Scoreboard / Gallery) →
"Paris, France — three years later" cutscene → **gameplay in Notre Dame** (M00: `ND_R01`, `ND_R03`):
textured cathedral, Van Helsing on screen, reflective floor, pause menu. Mr. Hyde's model loads.
Fence trails the semaphore by 6–14 (healthy, moving).

### Open
- ~5 fps: the toolkit's CPU rasteriser draws everything. Next: the D3D11 back end for the executor.
- Some dumps show a blue-cleared, mirrored scene: the floor-reflection render target captured mid-frame
  (draw surface ≠ scanout). Check what the window presents.
- Software methods 8 and 9 are unhandled (see the jump table); audio underruns (`[XA2] underrun`).

## Performance baseline — 2026-11-29

Notre Dame gameplay, Start pulsing (pause menu toggles), `RECOMP_PB_REPORT_MS=3000`:

| Back end | fps |
|---|---|
| toolkit CPU rasteriser (default, 16 host threads) | 2.6 – 7.6, mostly 3–5 |
| `VH_NULL_BACKEND=1` (decode + transform, draw nothing) | 23 – 36 |

So the guest CPU, the pushbuffer walk and vertex transform already sustain the game's ~30 fps; the
CPU rasteriser is the whole bottleneck. Next milestone: a D3D11 back end through
`nv2a_backend_register_with_present_sync()` (clear/draw/flip + guest-memory sync for surfaces the game
samples later, e.g. the floor reflection target), textures via `nv2a_backend_decode_texture()`.

## Boot 21 — 2026-11-29: Direct3D 11 renderer

`src/gpu/d3d11_backend.c`, registered by default (`VH_RENDERER=cpu` = toolkit CPU rasteriser,
`VH_NULL_BACKEND=1` = draw nothing). Interface: `nv2a_backend_register_with_present_sync()`.

- Colour surfaces → BGRA8 render targets keyed by guest address/size/pitch/bpp; depth → D24S8 per zeta
  address. Surfaces the guest changed (sparse hash ≠ our last readback/upload) are re-uploaded on bind.
- A texture whose address is a render target is sampled from the GPU copy (floor reflection works).
  Other textures: `nv2a_backend_decode_texture()` + cache keyed by address/size/format + sparse hash,
  mips via `GenerateMips`.
- Vertices arrive in logical surface pixels (x, y), z in depth units, rhw: VS rebuilds clip space
  with w = 1/rhw (perspective-correct UV/colour); z normalised by `SET_CLIP_MAX`.
- Blend / depth / stencil / colour mask / alpha test mapped from NV2A (GL enum) values; culling off.
- `present_sync`: the surface drawn last is read back into guest memory so the toolkit's window and
  dumps show it.

Result: copyright, cutscene, Notre Dame gameplay + pause menu render correctly, reflective floor
included. **~24 fps** steady in gameplay (CPU rasteriser 3–5 fps; null back end 23–36), 50+ fps in menus.

Known gaps: register combiners / stages 1–3 / fog are not in the `Nv2aBatch` interface (stage 0 ×
diffuse only) — some models look darker than on hardware; the per-flip readback stalls the GPU
(move presentation into the back end with its own swap chain → also enables resolution scaling).

## Profiling — 2026-11-30: the executor, not the renderer, was the limit

Build with `-DVH_PROFILE_SYMBOLS=ON` (PDB: full debug info for the toolkit and `src/`, public symbols
for the generated code) and run `py -3 scripts/prof.py --launch logs/x.log --delay 60 --seconds 20`
with the usual env: it samples every thread's RIP (Suspend/GetThreadContext), walks the stacks of
`nv2a_ack_thread` with dbghelp and prints per-thread CPU, flat hot spots and callers.
The D3D11 back end also prints per-frame ms (draw / texture / clear / sync) with its fps line.

Notre Dame gameplay before the fixes (~25 fps):

| Thread | CPU | Where |
|---|---|---|
| `nv2a_ack_thread` (pushbuffer executor) | 95% | `draw_primitive` 72% incl.: `ffp_vertex` 37% (`lit_color` 23%), clip/raster 19%; `strchr` 8.5%; host clock 11% |
| guest main (`WinMainCRTStartup`) | 76% | 85% in `sub_00152D20` — D3D spinning on the GPU |
| framebuffer window | 37% | `StretchDIBits` (GDI) |

The D3D11 back end itself was ~3 ms per frame (readback 1.1, texture hash/decode 1.0).
Without the readback (`VH_NO_READBACK=1`, diagnostic) ~28.5 fps.

Fixes (toolkit patch, see `tools/patches/README.md`):
- `draw_primitive` called `getenv("RECOMP_PB_EXEC_VERBOSE")` for every draw (MSVC getenv scans the
  environment: the `strchr`) — cached.
- `raster_batch_program` transformed every index; a per-batch post-transform vertex cache now
  transforms each distinct index once (`ffp_vertex` 37% -> 25%).
- `xbox_VblankAckHeld()` (a QPC read) once per ack pass instead of per register.

Result: gameplay **33–37 fps** (was 24–25), frames identical on the contact sheet. Executor 85% CPU,
15% idle. Remaining executor cost: `raster_xf_clipped` 24%, `ffp_vertex` 25% (lighting 15%).
`RECOMP_D3D_PRESENT=1` (toolkit's D3D11 window presenter) replaces the GDI blit; now in `run-dev.bat`.

## Boot 30–31 — 2026-11-30: own swap chain, async readback, resolution scaling

`src/gpu/d3d11_backend.c` now presents itself: a flip-model swap chain (`FLIP_DISCARD`, 2 buffers)
on the toolkit window's HWND, created on the first flip after the window has stepped aside
(toolkit patch: `xbox_FramebufferWindowSetExternal()` — the window releases its own D3D11 presenter,
stops drawing, keeps keys/F11/title/dumps). The finished surface is blitted 4:3-letterboxed into
the back buffer, `Present(0)` (`VH_VSYNC=1` for interval 1); resizing / F11 resize the buffers.

- Readback into guest memory is asynchronous: the flip copies the surface to one of two staging
  textures and maps the previous flip's — no GPU stall, guest memory one frame behind.
  `VH_READBACK=sync` restores the old behaviour, `VH_PRESENT=toolkit` hands presentation back
  to the window (readback then synchronous, as the window shows guest memory).
- `VH_SCALE=N` (1–4, default 1): every colour/depth surface is N× its guest size; viewport scaled,
  vertex maths unchanged (positions stay in guest pixels). Guest-written surfaces are uploaded
  through a guest-size texture and stretched; readback resolves through a guest-size target.
  At 2× the window shows a real 1280×960 image (sharp edges and text), reflections intact.
- PVIDEO overlay: the NV2A device model is not instantiated in this configuration
  (`nv2a_hook_pvideo_snapshot` fails), and the logos/intro XMVs play anyway — Van Helsing draws its
  movies as textures, so the presenter needs no overlay composition.
- `scripts/grab_window.py` captures the window client area (PrintWindow, PW_RENDERFULLCONTENT —
  works with flip-model swap chains) for visual checks of what the player sees.

A/B, Notre Dame gameplay, mean of the last five 10 s windows: toolkit presenter 30.4 fps; own
swap chain 30.3 / 32.4; own at 2× 31.4. Run-to-run variance (where the Start pulses land) is larger
than any difference: the presenter costs nothing and 2× is free on this GPU.

### Known issue: rare hang during USB init (fixed below: a stack overflow, not a hang)
Two of ~25 boots stopped at exactly the same log line (593 lines; after
`KeConnectInterrupt: vector 1 -> routine 0x0020796E context 0x01091D78`, when the framebuffer window
opens, before the first `[OHCI0] raised ... ISR claimed it`). Seen before the presenter changes too;
0/10 in a dedicated repro loop. The `cli`/`sti` no-ops reached there (`sub_00207A5C`, XPP) only guard a
frame-number/timer read pair, so they are not an obvious cause. Next time: `RECOMP_WATCHDOG_SECS=20`
to get the stuck thread's stack.

## Boot 32–34 — 2026-11-30: register combiners on the GPU

The executor now hands the back end the combiner interface (toolkit patch, `nv2a_backend.h`):
`Nv2aBatch.ex` (per vertex: specular `oD1`, fog-unit factor, all four stages' `(s,t,r,q)`),
`stages[4]` (texture per stage, with palette / cube face stride / texel-vs-normalised coordinates /
border colour), `combiner` (the `Nv2aCombiner` state), fog colour and clip-plane mode. Filled only for
transformed batches once the title has programmed the combiners (`rc_seen`), i.e. every 3D and HUD draw
in Van Helsing (`rc` count = draw count in the fps line).

`src/gpu/d3d11_backend.c` evaluates them in a second pixel shader, a line-for-line port of the
toolkit's `nv2a_combiner.c` (xemu psh.c rules: input mappings, dot products, mux on r0.a, scale/bias,
blue-to-alpha, per-stage or shared c0/c1, final combiner with V1R0 sum and E*F) plus the stage fetch
modes of `rc_stage_fetch` (none, 2D/3D projective, cube map, pass-through, clip plane; bump-env and
dot-product modes read zero as on the CPU path). Two vertex streams (base 28 B + extension 72 B),
four 2D + four cube SRV slots, per-stage samplers with border colour. Cube maps are uploaded as six
array slices (`face_stride` apart in guest memory); P8 textures now decode with their palette.
`VH_NO_RC=1` falls back to stage 0 x diffuse for comparison.

Result (window captures, `logs/rc/`): candles and the chandelier in the Notre Dame nave are lit
(dark on the old path), the floor reflection blends with the checker pattern, no garbage or missing
surfaces. Gameplay fps unchanged (~31; GPU cost of the interpreter is negligible here).

## Boot-time crash (~1 boot in 20) — found and fixed, 2026-11-30

Symptom: the process vanished right after `KeConnectInterrupt: vector 1 ... context 0x01091D78`,
no message. Exit code `0xC00000FD` (stack overflow) — the fault handler had no stack left to report.

Diagnosis tools (kept):
- `src/main.c`: a TLS callback gives every thread that starts in the executable a 32 KB stack
  guarantee, and the VEH prints a minimal report on `EXCEPTION_STACK_OVERFLOW` (no CRT/dbghelp:
  thread, RIP/RSP, raw frames with module+offset). Driver threads keep their stacks untouched —
  giving *them* a guarantee made the NVIDIA driver's small-stack threads overflow instead.
- `scripts/prof.py --dump-stacks --pid N`: every thread's symbolised stack (hang diagnosis).
- A boot loop that waits for an exit/stall and keeps the log (`hunt_hang.py`, scratch).

Cause: unbounded recursion in XDK USB code (XPP): `sub_00205068` (enumeration step) ->
`sub_00206957` (submit) -> immediate failure `0x80000300` because the device's hub extension
`[dev+0x1C]` is 0 -> completion `sub_00204BDA` -> retry `sub_00205068` -> ...
Why the hub extension was missing: XPP initialises OHCI controller 0 twice, ~0.1 s apart, re-using
the same KINTERRUPT (`0x002D5A20`) with a new extension as context (`0x80000784`, then
`0x01091D78`). The toolkit's OHCI model plugged the pad on the first tick the driver enabled RHSC;
when that landed between the two initialisations, the connect interrupt was serviced with the old
extension. Crash logs all show the ISR (`cli` in `sub_00207A5C`) before the second connect; good
logs after it. Not an SMP race: `RECOMP_DISPATCH_GATE=1` crashed too.

Fix (toolkit patch, `src/usb/ohci.c`): the device appears only after the driver has listened
(operational, MIE+RHSC, same HCCA) for `RECOMP_USB_PLUG_MS` (default 500 ms; a real port debounces
a connect for 100 ms+); a new HCCA restarts the wait.

## Fixed-function fog and specular — 2026-11-30

`ffp_vertex` left `oFog` at 0, which the fog unit reads as "no fog": every fixed-function batch —
most of the Notre Dame nave — was unfogged. It now generates the fog coordinate per
`SET_FOG_GEN_MODE` as xemu's vsh-ff.c does (eye-space radial distance, fog-plane distance `c[57]`
or its absolute value, specular alpha, or the vertex's fog attribute). With lighting off the vertex
specular colour now reaches `oD1` (combiner input v1). Result: the nave's blue distance haze, the
angel statue at the far end visible through it (`logs/rc/cmp_fog.png`); gameplay ~33 fps.
Not done: lit specular (specular power), texture-coordinate generation/matrices in the FFP.

## Fixed-function vertex blending (skinned characters) — 2026-11-30

Van Helsing showed only his hat and a coat flap; the rest of his body (and every skinned NPC)
drew zero triangles. `RECOMP_FRAME_TRACE` now prints a per-batch screen bounding box plus
`SET_SKIN_MODE` (0x0328) / lighting, which showed the culprits: all `skin 5` (4 matrices, last
weight generated) batches. `ffp_vertex` ignored the skin mode and pushed every vertex through the
composite matrix, which with skinning on holds projection x viewport only.

Fix (toolkit patch, `nv2a_pb_exec.c`): `ffp_skin_count`/`ffp_eye` blend the position (and normal)
over model-view matrices 0..n-1 (0x0480 + 0x40·k) with weights from v1, the "G" modes generating
the last weight as 1 − Σ others (xemu vsh-ff.c `append_skinning_code`); the blended eye-space
position then goes through the composite matrix. Lighting and fog use the same skinned eye
position. The PROJECTION register (0x0440) is never written by this title — don't use it.
Result: complete character with coat, arms, pistols, legs and floor reflection
(`logs/rc/b44_full.png`); 2x internal scale ~27 fps.
Also checked: the pause menu's greyscale backdrop + dark panel under the GPU combiners is the
real effect (the CPU path had missed it), not a regression.
Diagnostics added: `RECOMP_FRAME_TRACE_FLIPS=n` (trace n flips; this title flips twice a frame).
Not done: skinned normals use the model-view rows rather than the inverse model-view matrices.

## Fixed-function texgen + texture matrices; one eye transform per vertex — 2026-11-30

`ffp_texcoords` (toolkit patch) implements SET_TEXGEN_S/T/R/Q (0x03C0 + 16·stage + 4·comp: eye-linear,
object-linear, sphere map, normal map, reflection map; planes at 0x0840 + 0x40·stage + 0x10·comp) and
SET_TEXTURE_MATRIX_ENABLE (0x0420) / TEXTURE_MATRIX (0x06C0 + 0x40·stage), as xemu vsh-ff.c.
`RECOMP_FFP_TEXGEN_STATS=1` counts the modes: Notre Dame uses only NORMAL_MAP (~1.6 comps/vertex) and
some texture matrices, on stage 1 — which the combiners there don't read, so no visible change yet;
`RECOMP_FFP_NO_TEXGEN=1` turns it off for A/B. Stages the shader program leaves off are skipped.
Inverse model-view (0x0580) = model-view up to scale here, so normals via model-view rows stay.

Profile (`logs/prof47.txt`) then showed `ffp_eye` + `ffp_texcoords` at ~17% of the executor: the
eye-space position was computed up to four times per vertex (skin, lighting, fog, texgen). It is now
computed once in `ffp_vertex` and handed to `lit_color`/fog/texgen. Gameplay at 1x: ~25.5 -> ~31.5 fps
(the skinned characters added work since boot37's ~33).

## Fixed-function lighting per xemu (specular, spot, colour material) — 2026-11-30

`lit_color` became `ffp_light`, a port of xemu vsh-ff.c's lighting (checked against hardware by its
nv2a tests): SET_COLOR_MATERIAL sources for emission/ambient/diffuse/specular (material, vertex
diffuse, vertex specular), scene ambient + material emission, infinite/local/spot lights (spot cone
and the specular power both use the hardware's rational approximation (x+L)/(Mx+N), specular params
at 0x09E0), local-eye half vectors (SET_LIGHT_CONTROL bit 16, eye position 0x0A50). Then, as vsh.c:
SET_SPECULAR_ENABLE off -> oD1 = (0,0,0,1); on but not SEPARATE_SPECULAR (LIGHT_CONTROL bit 0) ->
lit specular folded into oD0, oD1 = vertex specular; alpha forced to 1 unless bit 17.

Driving the game: `RECOMP_PAD_LIVE=<file>` (toolkit) presses whatever is appended to the file
(`start`, `a`, `lup:3000`, ...). Boot flow without input: Vivendi/Saffire logos, copyright, Universal
intro movie (~50-100 s); `start` skips it -> title menu (Continue highlighted) -> `start` -> "Paris,
France — three years later" -> `start` x2 -> Notre Dame gameplay. Stick, pickups (power glyph) and HUD
work (`logs/rc/live_gameplay.png`). `RECOMP_PAD_PRESS` toggles pause every pulse, so fps
comparisons from it are unreliable (one run sat in the pause menu throughout).

## Fixed-function vertex stage on the GPU; native BC textures — 2026-11-30

With lighting/skinning/texgen done on the CPU, gameplay (same scene, driven by `RECOMP_PAD_LIVE`)
ran ~15 fps with the executor thread saturated. Toolkit patch: `nv2a_backend_enable_ffp(1)` makes
the executor hand fixed-function batches over untransformed (`Nv2aBatch.ffp`: one
`Nv2aFfpVertex` per distinct index, a triangle-list index buffer, and `Nv2aFfpConstants`, a
cbuffer-shaped snapshot of matrices, lights, texgen, fog and control words). The back end's
`ffp_vs` is a line-for-line port of `ffp_vertex`/`ffp_light`/texgen/fog (xemu vsh-ff.c rules);
near-plane and w clipping become `SV_ClipDistance` (clip.z >= 0, w >= 1e-3) instead of CPU
Sutherland-Hodgman; pixels go through the same combiner shader. `RECOMP_FFP_CPU=1` keeps the old
path for A/B. Result: 14.8 -> 29.8 fps in the same gameplay stretch, identical image.

Then textures: `backend_tex_desc` passed SET_TEXTURE_CONTROL1's stale pitch (2560, the frame
buffer's) for swizzled/DXT textures. The back end hashed pitch x height bytes — neighbouring
memory — so ~4 textures per frame "changed" and were re-decoded texel by texel, and the mip chain
was dropped (levels forced to 1). Now pitch/levels are only linear-format values and
`face_stride` always carries the exact byte span; the back end uploads DXT1/3/5 as BC1/2/3 with
the game's own mips (`VH_NO_BC=1` decodes as before). Gameplay: 0 texture re-uploads, tex time
5.4 -> 2.2 ms/frame; 30 fps (the game's cap) at VH_SCALE 1, 2 and 3; logos/intro ~56 fps.
Changing every frame now: only the 512x512 format-0x24 (YUV 4:2:2) movie textures, as expected.
`VH_TEX_LOG=n` logs the first n texture re-uploads.

## 30 -> 60: what the vsync was hiding — 2026-11-30

The "30 fps cap" was not the game's: during random play (`RECOMP_PAD_LIVE` monkey test, 4 min, no
crash) other views ran 52–58 fps. The start view's frame was just over 16.7 ms, so the paced 60 Hz
vblank (D3D's flip stall) quantised it to 30. `RECOMP_VBLANK_HZ=240` (toolkit, benchmark only: game
timing that counts vblanks runs fast) shows the real throughput: 62–74 fps uncapped before, 70–95
after these executor/back-end trims:
- back end: render-target guest hash only when a target is (re)bound, not per draw; texture lookups
  through a direct-mapped index, content hash once per texture per frame (epoch bumped at flip);
- executor: per-batch attribute readers (bounds check once per batch, inline decode, D3DCOLOR passed
  through as its word, absent attributes as constants); the `[GPU] draw #` line every 200 draws
  (~125 unbuffered stderr writes/s) only with RECOMP_PB_EXEC_VERBOSE; the pushbuffer method
  inventory counts every word only with RECOMP_PB_INVENTORY/RECOMP_PB_SCAN;
- fb_present: no 640x480 copy per flip for the toolkit window while an external presenter owns it
  (unless RECOMP_FB_DUMP).
Result: start view 30 -> ~58 fps at 1x and 2x. `sub_00152D20` (D3D KickOff: sets PFB 0x100410
bit 16 and spins until it clears) is where the guest waits; the executor acks it every 256 words,
and not while a flip is held — that wait is the vsync pacing itself.

## First human playthrough (prologue to Hyde) — 2026-11-30

Johnatan played the prologue through the Hyde fight on the double-clickable exe. Reported: no music
at any point; a buggy line at the frame edges "like a wrong resolution"; after Hyde died, stutter
and fps drop. `logs/last-run.log` of that run (copy: save in `logs/save_backup_postboss`):
- 60 fps flips throughout, so the stutter is not the renderer;
- after the boss, `d:\\data\\sounds\\xmu0_6.xib` (mission 0-6 music bank) is opened ~19 times a second
  (2236 opens, all succeed) until the end — the music system retrying a start in a loop. Before the
  boss no xmu file is opened at all (the title menu opens `xmn.xib`, gameplay `xam15_30.xib`,
  cutscenes `xcn0_6.xib`);
- `KeBugCheck(0x0A)` x6 some 20 s after the boss (the bridge logs and returns; now it also prints
  the guest return addresses), then an access violation in `sub_000FE1E3+0x3041` reading a wild
  pointer (0xBE5C698A) -> game closed.
APU voice trace (`RECOMP_APU_TRACE=1`, `RECOMP_APU_VOL_TRACE=<voice>` new: who wrote a voice's
volume): in the menu and gameplay no voice is a music stem; 72-75 are 3D emitters attenuated by
distance in game code `sub_00103DC0` (below 1e-4 -> -10000 mB), 68-71 the ambience. So the music
is never started, not muted. Next: find the musicset/startmusic script path and why its stream
start fails (stream slot / async read completion), and the bug check's caller.
The edge line did not reproduce in captures (1x, 2x, window resized to 16:9 / 5:4: clean edges).

### Second playthrough: the crash after Hyde, the edge line — 2026-11-30

- **Memory corruption by the USB model (fixed).** Contiguous memory was handed out from physical
  0x1000 up, overlapping the image's addresses; the HCCA got physical 0x102000, `ohci.c`'s
  `bus_resolve` sends image-range addresses to the image, so the controller read .text bytes as
  endpoint pointers and wrote through them into .data. First casualty: the sound library's free()
  pointer `[0x232798]` -> 0xCCCCCCC0 three seconds into every boot (the `[ICALL] 0xCCCCCCC0` line
  every log had). Found with the new hardware write watchpoint `RECOMP_WATCH=<va>`. Fix:
  `RECOMP_CONTIG_AVOID_IMAGE=1` (blocks above the image, as the console's kernel keeps them), now
  a default of the exe and run-dev.bat. The user's two crashes after Hyde (wild pointers in
  `sub_000FE1E3`, `sub_00095C00`, wild ICALL targets 2 / 0xA / heap pointers, bug check 0x0A) are
  consistent with this corruption; not re-verified past Hyde yet.
- **Guest CPU lock on by default** (`RECOMP_GUEST_LOCK=1`): three guest threads (main, a worker,
  the sound thread at 0xF32C0) ran on separate host cores. Same fps in Notre Dame (~60).
- **Edge line (fixed):** screen positions are now snapped to 1/16 px like the NV2A (xemu
  `roundScreenCoords`); XDK's +0.53125 offset left column 0 / row 0 never drawn, so the frame kept a
  stale 1-px line at its left edge.
- Music: in mission 1 the music voice (stereo ADPCM ring, v74, refilled from `xmu0_6.xib` in 108 KB
  reads) starts and plays (`RECOMP_APU_VOICE_LOG=1` traces voice on/off/pause with the guest caller;
  `RECOMP_FILE_TRACE=<substr>` traces opens/reads/closes of matching files).
- `logs\\prev-run.log` keeps the run before the last.

### Vertex programs on the GPU — 2026-11-30

Mission 1 (Vaseria Village) ran at 30 fps: the executor interpreted the title's vertex programs
on the CPU (`vsh_run_decoded` + `run_mac` ~35% of the executor, the main thread spinning in D3D
waiting for it). `nv2a_vsh_interp.c` now also writes the decoded program as one HLSL function
(`nv2a_vsh_program_hlsl`, same rules as the interpreter plus `vsh_finish` / `transform_vertex`'s
fix-ups), the executor hands the back end the batch's inputs + the 192 constants
(`Nv2aVshBatch`, `nv2a_backend_enable_vsh`), and `d3d11_backend.c` compiles each program on a
worker thread (until ready its batches stay on the CPU, so no hitch). Village: **30 -> 60 fps**;
the frame matches the CPU path except sub-pixel edges. `RECOMP_VSH_CPU=1` = old path. Programs
that write c[] stay on the CPU.
Also: present the last *screen-sized* target, not the last drawn (a 126x126 shadow-map pass could
be last); the counter `offscreen-last flips` on the fps line says it has not happened yet.
Open: user reports background audio crackle and flickering shadows in mission 1 -- the APU's
output WAV (RECOMP_AUDIO_WAV) shows no dropouts or clicks and the host never starved; not
reproduced.

## How frames reach the screen: three buffers, no wait for the copy — 2026-12-23

Player reports say the frame rate drops in the second level (VH-012). Every lab run until now was windowed and set
`VH_READBACK=nonblocking`, which players do not get. Three things in `d3d11_backend.c` changed:

- **Three back buffers instead of two.** With a flip-model swap chain the screen holds one buffer for a whole refresh. With two, the
  only free one is that buffer, so a frame that misses a refresh waits for the next, `VSync` off or not. Fullscreen at 60 Hz with a
  GPU at ~20 ms per frame: 30.0 fps with two, 48 with three.
- **A busy copy is skipped, not waited for** (`VH_READBACK=wait` brings the wait back). The copy into guest memory only serves dumps
  and guest code that reads the frame.
- **At most two frames queue for the GPU** (`VH_FRAME_QUEUE`). The wait used to cap that by accident; without it Windows allows
  three, which measured the same speed and one more frame of lag.

Lab aids that came with it: `VH_GPU=warp` draws with Microsoft's software renderer (a second opinion on the picture; the village gate
matched the RTX within 0.7/255 on average), `VH_D3D_DEBUG=1` logs the runtime's validation (none in the menu and the village; a wrong
call put in on purpose was reported), and the log now names the GPU, its driver and a lost device.

## The executor drops points and lines, and this title loses nothing by it — 2026-12-23

`nv2a_pb_exec.c` draws triangles, strips, fans and quads; primitive types 1–4 fall through its switches. Counted per type on the EU/AU disc:
the alley fight sends none, the cathedral (save to the chandelier crossing) sends one line strip per frame in some scenes, always the same:
90 vertices, fixed function, opaque, width 1. Its vertices are a unit wire sphere, three circles of 30 in red, green and blue, and its
modelview has a zero 3x3 part, so every vertex lands on one point. It is a developers' gizmo switched off by scale, invisible on the console too.

Drawing lines as thin rectangles worked in the lab (the triangle clipper needs no change: a constant screen offset is linear in clip space)
and showed nothing new, so it is not in the build. If a scene turns up with a line whose vertices differ, start from there.

## The picture freezes, the music goes on: a lost update in DirectSound (VH-016) — 2026-12-23

What a frozen process looks like: `[GPU] 0.00 fps (N flips)` with the same N every 10 s while the `[READ]` lines of the music stream go on.
The harness now calls that a hang (`no_hang`, and "FROZEN picture" in triage).

Chain, read from the live process (EU/AU addresses; scripts and output in `logs/lab/20261223/vh016-hang/`):

1. The game's thread sits in `0x00101FF0`: stop a sound, then poll its status until it has stopped. Every sound that is stopped by hand goes through it.
2. The voice had ended, and the APU model reported it every frame, in turn with 11 others. DirectSound's interrupt (`0x001E42AB` > `0x001E3B05`)
   frees an ended voice only while the counter at `CMcpxAPU+0x84` is 0: somebody walking the voice lists has it above 0.
3. The counter was stuck at 1 with nobody inside. It is a plain `inc`/`dec` at 16 places, all at raised IRQL. On the console the one CPU keeps the
   deferred routine (DPC, `0x001E39D8`) out while a thread is raised. Here the DPC runs on the timer thread, beside the game's thread, and one of
   the two updates was lost.

Writing 0 to the counter in the frozen process freed all the voices at once and the game went on.

Fix: `RECOMP_DISPATCH_GATE=1`, the toolkit's one-CPU gate, is now a launch default. `RECOMP_GUEST_LOCK` does not cover this: it orders the guest's
threads among themselves, and a DPC never takes it. To force the race, hold each of the 16 values for 100 us between the read and the write: with the
gate off the game froze four times out of four (the alley fight twice, the scene after the chandelier jump, the blow that ends the Hyde fight); with it
on the counter always came back to 0 and all four went through. The lost update itself shows nothing: the freeze comes later, at the next forced stop.

The three `cli`/`sti` pairs in the image need nothing: a boot-time code patch, an IDT setter nobody calls, and a consistent read of the USB frame clock.

## What the render thread was waiting for: a flush answered once per 256 commands — 2026-12-23

XDK D3D's KickOff (EU `sub_001530A0`, US `sub_00152D20`) sets PFB `0x100410` bit 16 and spins until it clears, before it writes `DMA_PUT`. On the
console that is a write-buffer flush, microseconds. Here host memory is coherent and there is nothing to flush, but the bit was cleared only by the
GPU thread: once per pass and, inside a walk, once per 256 commands. A long command in between held the answer longer. About 22 kickoffs a frame,
0.12 ms each.

It hid well: a sampler shows the title's own function as the hottest one (64 % of the render thread's working samples in the Hyde cutscene), which
reads as "the game is heavy". A tight self-loop on a register address is a wait, not work.

- `nv2a_pb_scan.c`: a pending flush is answered at the walk's next command. Reading the register costs one load per command; the answering pass, which
  reads the clock, still runs only when asked or every 256 commands.
- `nv2a_pb_exec.c`: the software depth buffer (1280x1024 floats) is cleared only when the software rasteriser draws. It was three clears a frame,
  0.3 ms each, on the same thread that owes the answer.

| Switched inside one run, 4x fullscreen | before | after |
|---|---|---|
| Render thread, share of one core (`ab1a`) | 33 % | 16 % |
| Frames of 25 ms or more, per minute (`ab1a`) | 11.8 | 2.1 |
| The same with 16 busy processes (`ab1load`) | 160 | 69 |
| Mission 1 with 16 busy processes (`ab1load`), in 20 s | 106 | 15 |

`ab1a` and `ab1load` compare against no wait at all; `ab2a` shows the shipped form does as well (0.16 ms of wait left per frame, render thread 15 % in
both). The generated code did not change, so neither did its hashes. Tests: `harness/tests/test_toolkit_gpu_thread.py`.

Measuring on a PC in use: a comparison between runs means little, because a browser tab or another game moves the numbers more than the change does.
Switch the behaviour every few seconds inside one run and count per phase.

## A click for every late wake-up: the sound thread's priority — 2026-12-23

The APU frame thread makes the sound a few milliseconds ahead of the device. At normal priority a busy PC woke it later than that and the device ran
dry: `[XA2] underrun`, a click. The count follows the load of the PC: none on the Hyde route with the PC free, 78 with 16 busy processes.

`RECOMP_APU_PRIO=15` (time-critical, now set by the exe) ends it. Switched every 4 s inside one run under that load plus a compiler, 36 phases each: 111 underruns at
normal, none at 15 (`au1a`); none in the 69 phases of the next run (`au1b`). Frame times did not change. The thread takes 5-10 % of one core and sleeps
between frames. The vblank threads got the same treatment before (`RECOMP_VBLANK_PRIO`).

## A clip is not a surface: cutscenes that stood still — 2026-12-23

Reported again on 0.2.0-1a5edc17: in the Hyde cutscene the picture freezes when the camera is about to change, with the sound going on, at a steady 60 fps.

- Recorded at the swap chain (`23192956-tua`, `23193540-txa`): in 7 stretches of the scene, about 29 of 68 s, every picture equals the one three frames before. The
  title draws new frames all along; its three back buffers (`0x80448000`, `0x80574000`, `0x806A0000`) each keep an old one.
- The frame trace shows what those shots have in common: near the end of the frame the title narrows `SET_SURFACE_CLIP` to 639x340 at (0,68) and blends the
  last frame over this one (constant alpha), then widens the clip to 640x480 for the black bars.
- `target_get` took the clip for the surface's size. Each change dropped the target and refilled a new one from guest memory, which holds what the
  readback left there three frames ago. The merge of 126x126 into 128x128 (`VH_MERGE_PX`, 2026-12-05, the shadow maps) was the same defect, patched for that size only.
- Now a surface is its address, pitch and format. `Nv2aSurface` carries the clip's origin; the back end sets it as the scissor, and the target only grows.
  `VH_MERGE_PX` is gone. A clear covers `SET_CLEAR_RECT`, cut to the surface; the title has only sent whole ones so far.
- With it: `23194629-tya` (the scene) and `23195125-trm3` (roof, train, 40 s of mission 1) have no repeated stretch.

The thin line at the left (VH-004) is another thing: the bars start at x = 0.53, half a guest pixel in, which is two uncovered columns at 4x. `edge_snap` puts
an edge within the first half pixel on the surface's edge above 1x.

What the frame times could not see: the frames were on time, and old. To check a picture that "freezes", compare each picture with the ones before it.
Tests: `harness/tests/test_backend_surface.py` (the back end on WARP), `pb_clip_test.c`.

## The gate in slices is the title's own effect — 2026-12-23

In the scene before the gate of mission 1 (`M01/TF_R03`), the posts and the rocks behind the red mist look cut into horizontal slices, each moved sideways.
It is not a defect of the renderer. `sub_00070B50` copies the screen to another buffer and draws it back as a grid of 20 columns by 32 strips, shifted
by `0.01 * sin(1000 deg * row / 32 + phase)` of the half-size copy, at most 3.2 of its pixels, the sign alternating from column to column. The offset is computed
once per strip, and the original code stores that one value in the upper and the lower vertex (`fst [esi-8]` at `0x00070DA8`, `fstp [esi-8]` at
`0x00070DAE`), so neighbouring strips do not meet. The vertices captured in `23203359-cs3` show the same numbers. Higher resolutions make the steps sharper.
