# Roadmap

| Phase | Milestone | Status |
|---|---|---|
| 0 | Prior-art search, platform choice (Xbox over PS2), toolkit evaluation | Done (2026-11-29) |
| 1 | XBE identification: VU-041, XDK 5788, sections, entry 0x000F9F6F, 159 kernel imports | Done (2026-11-29) |
| 2 | `tools.disasm` over every code section (.text, D3D, XMV, D3DX, XGRPH, DSOUND, XPP): 13,354 functions (.text 10,216 · DSOUND 789 · XGRPH 770 · D3D 723 · D3DX 526 · XPP 250 · XMV 80), 175 s | Done (2026-11-29) |
| 3 | `tools.func_id` (12 CRT, 2,034 XDK-section callers, 10,606 virtual methods) → `tools.abi_analysis` (13,354 entries, 1,476 thiscall) | Done (2026-11-29) |
| 4 | Decision: **lift every XDK section** (LLE; GPU via the toolkit's NV2A pushbuffer executor, like SSX3-recomp), HLE overrides later. `tools.recomp --all --split 250`: 13,365/13,365 translated, 0 failed, 1,357,656 lines, 64 `RECOMP_UNIMPL` (cli/sti/sgdt/ljmp in XDK init; bound/outs*/ins*/das/arpl around 0x1D80xx in XGRPH = data decoded as code). First MSVC build: `GabrielRecomp.exe` (Release, 20.8 MB) | Done (2026-11-29) |
| 5 | Boot bring-up: logos, XMV intro, title menu, cutscene, **gameplay in Notre Dame (M00)** | Done (2026-11-29) |
| 5b | Direct3D 11 back end (`src/gpu/d3d11_backend.c`): gameplay ~24 fps, reflections OK | Done (2026-11-29) |
| 5c | Executor profiling + fixes (vertex cache, hot getenv): gameplay ~25 -> ~35 fps; `scripts/prof.py` sampling profiler | Done (2026-11-30) |
| 5d | Own swap chain on the toolkit window, async readback, `VH_SCALE` internal resolution (2× = 1280×960, no fps cost) | Done (2026-11-30) |
| 5e | Fixed-function vertex stage (skinning, lighting, texgen, fog) as a D3D11 vertex shader; DXT as native BC with the game's mips; texture-hash fix: gameplay 15 -> 30 fps | Done (2026-11-30) |
| 5f | Per-frame texture hash + direct-mapped lookup, batch attribute readers, executor log/copy trims: start view 30 -> ~58 fps (60 Hz vsync), uncapped ~70–95 (`RECOMP_VBLANK_HZ`) | Done (2026-11-30) |
| 5e | Register combiners on the GPU (4 stages, cube maps, P8), fixed-function fog + specular; boot-time USB stack overflow fixed (60/60 clean boots) | Done (2026-11-30) |
| 5f | Renderer: lit specular, FFP texgen/texture matrices, bump-env/dot-product stage modes; audio next | Next |
| 6 | Audio (DirectSound + DSP image), XMV movies, input, saves | Pending |
| 7 | Playable start-to-finish; widescreen / high FPS / resolution options | Pending |
| 8 | Release pipeline: build-on-player-PC `--prepare`, RecompLauncher listing | Pending |
