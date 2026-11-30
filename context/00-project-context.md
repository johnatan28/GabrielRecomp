# GabrielRecomp — Project context

Static recompilation of **Van Helsing (2004)** for the original Xbox into a native Windows program.
Started 2026-11-29. Sister project of ZarathosRecomp (Ghost Rider, PS2), developed in parallel.
Public repo: https://github.com/johnatan28/GabrielRecomp — "Gabriel" is Van Helsing's true identity in
the 2004 film, mirroring ZarathosRecomp's naming.

## Platform decision: original Xbox (not PS2)

The game (Saffire / Vivendi Universal Games, May 2004) shipped on PS2, Xbox and GBA. Xbox was chosen:

- The Xbox version is the technically superior release (resolution, frame rate, textures).
- Xbox is x86 (Pentium III) + D3D8: the recompiler translates x86 → C and reimplements the kernel and
  XDK at the API level. There is no VU0/VU1/GS/IOP to emulate — the main source of bugs and slowness in
  PS2 recomps such as ZarathosRecomp.
- Mature original-Xbox recomp toolkits already exist, with several shipped ports.

Fallback: PS2 via PS2Recomp or ps2-native-recomp. PS2 serials: SLUS-20738, SLES-51908, SLPM-65723.

## Prior art (2026-11-29)

- No Van Helsing recomp existed on any platform.
- `Cwf1997/vanhelsing` — an Xbox "decomp" that is only a skeleton (2 commits, Dec 2025).

## The dump (`game/`, git-ignored)

- Extracted folder: `default.xbe` (2,314,240 bytes, MD5 `07d8ee885d89f02734fdf1a960128743`), `stats.xbe`,
  `data/`, `media/` — 231 files, 2.3 GB. `*.GRP.bin` names are the real names (the XBE references `.GRP.BIN`).
- XBE: title "Van Helsing", Title ID `56550029` (**VU-041**, same serial as the retail disc, Redump #19506),
  region mask 0x7 (worldwide, matching the single retail disc), cert version 1, built 2004-03-16 02:17 UTC,
  PDB path `c:\van\src\build\xbx\release\van.exe`, entry 0x000F9F6F, base 0x10000, 159 kernel imports.
- **XDK 5788** for every library (XAPILIB, D3D8, XBOXKRNL, LIBCMT, XMV, D3DX8, XGRAPHC, DSOUND), release libs.
- Sections: .text@11000+13A14C, D3D, XMV, D3DX, XGRPH, DSOUND, XPP, .rdata, .data, DOLBY, $$XTIMAGE,
  $$XSIMAGE, .XTLID.
- Media: 14 XMV movies (no Bink), Xbox shaders (`.psh`/`.vsh`), DSP image `xbxDSP1.bin`; XACT banks in
  `media/` belong to `stats.xbe`.
- Internal build leftovers: `make.bat` (`gdfutil . vh_xbx_03152004_741.iso`) and `data/watermark.ini`
  ("Saffire Internal" watermark, `current=none`). Most likely the final / gold-candidate build
  (build 741, 2004-03-15). **Not confirmed** against a retail XBE hash.

## Toolkit: `sp00nznet/xboxrecomp`

| Toolkit | Verdict |
|---|---|
| `TGP482/XboxXBERecomp` | Signatures only for XDK 4831 and 5849 (5659 has layout only) — **5788 unsupported**. |
| `sp00nznet/xboxrecomp` | Title-agnostic Python pipeline + MSVC runtime (D3D8→D3D11, DSound, XInput, XMV). **Chosen.** |

Pipeline results so far:
- `tools.xbe_parser` → `game/default_analysis.json` (must be named `<stem>_analysis.json`).
- `tools.disasm --text-only` (107 s) → ~12.4k functions in `.text`.
- `tools.func_id` → 4,642 classified game functions, 7,799 unknown, 365 xdk_caller, 12 CRT.
- Open decision: calls into unswept XDK sections (D3D ~138, DSOUND ~50, XPP 13, XMV 10, XGRPH 8, D3DX 4)
  — lift with `--extra-sections` or route to runtime HLE. Then `tools.abi_analysis` (mandatory) → `tools.recomp`.

## Environment (Windows)

- MSVC: VS2022 BuildTools (CMake at `.../BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin`).
- Python 3.14 with `capstone`. Vulkan SDK 1.4.363.
- LLVM/Clang + Ninja are not installed (only needed for XboxXBERecomp).

## Clean-room rules

See `AGENTS.md` §1 and `CONTRIBUTING.md`.
