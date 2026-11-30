# Roadmap

| Phase | Milestone | Status |
|---|---|---|
| 0 | Prior-art search, platform choice (Xbox over PS2), toolkit evaluation | Done (2026-11-29) |
| 1 | XBE identification: VU-041, XDK 5788, sections, entry 0x000F9F6F, 159 kernel imports | Done (2026-11-29) |
| 2 | `tools.disasm --text-only`: ~12.4k functions in `.text` (107 s) | Done (2026-11-29) |
| 3 | `tools.func_id` (4,642 game / 7,799 unknown / 365 xdk_caller / 12 CRT) → `tools.abi_analysis` | In progress |
| 4 | Decide lift vs HLE for D3D, D3DX, XGRPH, DSOUND, XMV, XPP sections; `tools.recomp`; first MSVC build of `GabrielRecomp.exe` | Pending |
| 5 | Boot bring-up: kernel bridge, D3D8 device, first frame | Pending |
| 6 | Audio (DirectSound + DSP image), XMV movies, input, saves | Pending |
| 7 | Playable start-to-finish; widescreen / high FPS / resolution options | Pending |
| 8 | Release pipeline: build-on-player-PC `--prepare`, RecompLauncher listing | Pending |
