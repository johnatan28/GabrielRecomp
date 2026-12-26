<div align="center">

<img src="assets/banner.svg" alt="GabrielRecomp — Van Helsing (2004), Original Xbox to native PC" width="100%">

<br>

[![Origin](https://img.shields.io/badge/Origin-Original%20Xbox-0f7c10?style=for-the-badge&logo=xbox&logoColor=white)](#-the-quarry)
[![Target](https://img.shields.io/badge/Target-Windows%20x64-1a0b16?style=for-the-badge&logo=windows&logoColor=white)](#-forging-the-weapon-build)
[![Method](https://img.shields.io/badge/Method-x86%20%E2%86%92%20C%20static%20recomp-7a1022?style=for-the-badge)](#-the-ritual-how-it-works)
[![Toolkit](https://img.shields.io/badge/Toolkit-xboxrecomp-b8954f?style=for-the-badge&logo=github&logoColor=white)](https://github.com/sp00nznet/xboxrecomp)
<br>
[![Status](https://img.shields.io/badge/Status-Test%20releases-a3485a?style=flat-square)](https://github.com/johnatan28/GabrielRecomp/releases/latest)
[![XDK](https://img.shields.io/badge/XDK-5788-3a0d12?style=flat-square)](#-the-quarry)
[![Serial](https://img.shields.io/badge/Serial-VU--041-3a0d12?style=flat-square)](#-the-quarry)
[![License](https://img.shields.io/badge/License-GPL--3.0-b8954f?style=flat-square)](./LICENSE)
[![PRs](https://img.shields.io/badge/PRs-welcome-0f7c10?style=flat-square)](./CONTRIBUTING.md)

<br>

<a href="https://recomplauncher.com/game/gabrielrecomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

<br>

*"We are the Left Hand of God, Gabriel."* — and now his game runs without the console.

**[How to play](#-how-to-play)** ·
**[Roadmap](#-the-hunters-log-roadmap)** ·
**[Bestiary](#-the-bestiary-subsystems)** ·
**[How it works](#-the-ritual-how-it-works)** ·
**[Build](#-forging-the-weapon-build)** ·
**[Contribute](./CONTRIBUTING.md)** ·
**[Buy me a coffee](#-buy-me-a-coffee)**

</div>

---

## 🩸 What is this?

**GabrielRecomp** is an unofficial, fan-made **native PC port** of **Van Helsing** (Saffire / Vivendi Universal Games, 2004) for the **original Xbox**.

It is a **static recompilation**: the game's own x86 code is translated **ahead of time** into C, compiled with a modern compiler, and linked against a runtime that stands in for the Xbox kernel, Direct3D 8, DirectSound and the rest of the XDK. There is no emulator and no interpreter at play time — Gabriel's crossbow fires on your CPU directly.

> [!NOTE]
> No Van Helsing recompilation existed for any platform when this project started. The Xbox version was chosen over the PS2 one on purpose: it is the better-looking release, and an x86 + D3D8 game has no VU/GS/IOP hardware to emulate.

> [!CAUTION]
> **This repository contains no game code or data**: no disc images, no `default.xbe`, no extracted assets, no generated C, no built game executables. Everything game-derived is produced **on your own PC, from your own copy**. Please don't ask for disc images.

---

## 🎮 How to play

> [!IMPORTANT]
> **[Test releases](https://github.com/johnatan28/GabrielRecomp/releases/latest).** This is a work in progress. It is playable start to finish in maintainer tests, with rough edges remaining; other copies and PCs may vary. The latest version is **0.2.0**.

**New in 0.2.0**

- Fixed a freeze in which the picture stopped while the music went on.
- Fixed cutscenes whose picture stood still, or jumped back to the previous camera, while the sound went on.
- Fixed the thin line at the left edge of the picture at 2x and above.
- Higher and steadier frame rate: a fullscreen fight that fell to 30–32 FPS in 0.1.3 at 4x now stays at 58–60 on the test PC (GeForce RTX 2070 SUPER).
- Less stutter and crackling sound, mainly on a busy PC.
- Music and 3D sound at the levels measured from the game's own sound program, steadier moving shadows, and 3D weapons in the inventory that are no longer black.
- The window title no longer shows the frame rate and draw count.

The maintainer played the Hyde fight, the scene after it and the start of the first mission at 4x and found nothing wrong. The rest was measured in test runs; other players have not confirmed it yet.

**Still open**

- A freeze at the chandelier in the first level was reported. The freeze fixed in 0.2.0 can happen right after that jump, but the player's log was never seen.
- The selected weapon was reported as not highlighted. It could not be reproduced.
- Radeon and Intel graphics cards and laptops were not tested.
- Native 16:9 and the Spanish option (Europe/Australia disc) are experimental.

Bug reports with the logs (`recompdata\logs`) are welcome.

You will need:

| | |
|---|---|
| 🎯 **Game** | *Van Helsing* for the **original Xbox** (Title ID `56550029`). The serial alone does not confirm compatibility. |
| 💿 **Your copy** | A dump of **your own disc**: a full ISO, an XISO, or an extracted folder with `default.xbe` + `data/` + `media/`. The release recognizes the exact USA, Europe/Australia, and original 741 executables. Playable start to finish in maintainer tests. |
| 🖥️ **PC** | 64-bit Windows 10/11 with a Direct3D 11 GPU |
| 🚀 **Easiest way** | [RecompLauncher](https://recomplauncher.com/game/gabrielrecomp): pick your disc image and press Play — it checks the copy, prepares it and starts the game |

**On its own:** download `GabrielRecomp-vX.Y.Z-windows-x64.zip` from [Releases](https://github.com/johnatan28/GabrielRecomp/releases/latest), extract it anywhere you can write to, start `GabrielRecomp.exe`, choose your disc image or folder and press **Install**. The game is built on your PC from your copy (a one-time step that can take a while; nothing is downloaded), then **Play**. Everything stays in the `recompdata` folder beside the exe. The download contains no game code or game files.

Options (all off = the original game): resolution 1x–4x of 640×480, wide screens (black bars, blurred sides, zoom, stretch or experimental native 16:9), VSync and fullscreen (F11 / Alt+Enter in game). The fireplace ambience and menu sounds are optional and off by default. Game language: experimental Spanish for the Europe/Australia disc.

---

## 🕯️ The Hunter's Log (roadmap)

| | Phase | Milestone | Status |
|:-:|---|---|:-:|
| ✝️ | **0** | Prior-art search, platform choice (Xbox over PS2), toolkit evaluation | ✅ Done |
| 🔍 | **1** | XBE identification — VU-041, XDK **5788**, 13 sections, entry `0x000F9F6F` | ✅ Done |
| 🗡️ | **2** | Disassembly of every code section (`.text` + statically linked XDK) — **13,354** functions | ✅ Done |
| 🧪 | **3** | Library identification & calling-convention recovery — 13,354 ABI entries (1,476 `thiscall`) | ✅ Done |
| ⚒️ | **4** | Lift to C — **13,365/13,365** functions, 0 failed, ~1.36M lines of C; native `GabrielRecomp.exe` builds with MSVC | ✅ Done |
| 🌕 | **5** | Boot bring-up: kernel bridge ✅, file I/O ✅, **logos, copyright and the full intro movie on screen** ✅, menus + controller ✅, **first level (Notre Dame) playable on screen** ✅ | ✅ Done |
| ⚡ | **6** | Direct3D 11 renderer for the NV2A executor — own swap chain, internal resolution scaling (`VH_SCALE`), fixed-function vertex stage on the GPU, native BC textures; 58–60 fps in fullscreen up to 4× on the test PC (CPU rasteriser: ~4) | ✅ Done |
| 🐺 | **6b** | Audio (DirectSound/DSP: ambience and effects ✅, music plays, balance against the console not confirmed), controller mapping, saves (one data folder ✅) | 🟡 In progress |
| 🎨 | **6c** | Renderer accuracy: register combiners on the GPU, 4 texture stages, cube maps, fog | ✅ Done |
| 🏰 | **7** | Playable start-to-finish + extras: all 90 rooms of the Europe/Australia disc load ✅, full playthrough ✅ (maintainer tests), native 16:9 experimental, resolution scaling ✅, high FPS ⬜ (the original is the default) | 🟡 In progress |
| 📦 | **8** | Release pipeline: build-on-player-PC setup step ✅, installer window ✅, releases v0.1.0 to v0.1.3 and v0.2.0 ✅, RecompLauncher listing ✅ | 🟡 In progress |

Detailed notes for every step live in [`context/`](./context/).

---

## 🦇 The Bestiary (subsystems)

Every monster Gabriel faces is a piece of the Xbox that has to be slain — reimplemented natively on the PC.

| | Monster | Subsystem | What has to happen | Status |
|:-:|---|---|---|:-:|
| 🧛 | **Count Dracula** | Direct3D 8 / NV2A (`D3D`, `D3DX`, `XGRPH` sections, `.psh`/`.vsh` shaders) | XDK D3D lifted as-is; NV2A pushbuffer executed by the toolkit, drawn by our **D3D11 renderer** (register combiners in a pixel shader) | 🟡 gameplay renders with combiners + fog |
| 🧟 | **Frankenstein's Monster** | Xbox kernel (159 imports: memory, files, threads, crypto, HAL) | Stitch every import onto Win32 | 🟡 159/159 bridged |
| 🐺 | **The Wolf Man** | DirectSound + DSP (`DSOUND`, `DOLBY`, `xbxDSP1.bin`) | Software mixer, ADPCM, streams, effects image | 🟡 ambience, effects and music; balance not confirmed |
| 🧪 | **Mr. Hyde** | x87 FPU stack, SSE/MMX inside game code | Lift faithfully, precision included | 🟡 lifted; runs in gameplay |
| 🦇 | **The Brides** (Aleera, Marishka, Verona) | XMV movies (`XMV` section, 14 `.xmv` files) | Decode Xbox Media Video onto a texture | ✅ intro plays |
| 🔧 | **Igor** | XAPI: controllers, saves, `XPP` peripheral code | Pads through XInput/SDL, saves under one data folder | 🟡 USB pad model wired; saves in one data folder |
| ⛏️ | **The Dwergi** | MSVC CRT / LIBCMT | Mostly lifted as-is; a few hand overrides | 🟡 lifted; runs in gameplay |

---

## 🔮 The Ritual (how it works)

```mermaid
flowchart TB
    A[💿 Your Van Helsing disc<br/>VU-041] -->|extract| B[default.xbe<br/>+ data/ + media/]
    B --> C[xbe_parser<br/>headers · sections · kernel imports]
    C --> D[disasm<br/>functions · CFG · jump tables]
    D --> E[func_id + abi_analysis<br/>CRT · XDK · game · calling conventions]
    E --> F[recomp<br/>x86 → C]
    F --> G[MSVC / clang]
    H[xboxrecomp runtime<br/>kernel · D3D8→D3D11 · DSound · XInput] --> G
    I[GabrielRecomp overrides<br/>game hooks & fixes] --> G
    G --> J[🗡️ GabrielRecomp.exe]
```

**What lives where**

- **This repo** — game-specific configuration, hand-written overrides, the launcher/setup program, docs. Clean-room only.
- **[sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp)** — the title-agnostic recompiler and runtime libraries (MIT; parts derived from xemu under LGPL-2.1+).
- **Your PC** — your dump, the generated C, and the built game. These never leave it.

---

## 📂 Repository layout

```text
GabrielRecomp/
├── 📁 .github/           issue forms, PR template
├── 🖼️ assets/            project artwork (original, no game assets)
├── 📜 context/           project context, roadmap, RE notes, launcher readiness
├── 🧩 src/               runtime glue, overrides, the GabrielRecomp.exe launcher (src/stub)
├── 🚀 launcher/          setup step (prepare.py), release packaging, player README
├── 🧪 harness/           tests, bug records, run/evidence tooling
├── 📜 scripts/           dev helpers (run-dev.bat, profiler)
├── 💿 game/              your dump goes here (git-ignored)
├── 🧰 tools/             toolkit checkouts (git-ignored); tools/patches/ = our toolkit patch
├── 🤖 AGENTS.md          rules for AI coding agents & contributors
├── 🚀 recomplauncher.json
├── 🤝 CONTRIBUTING.md · CODE_OF_CONDUCT.md · SECURITY.md
└── ⚖️ LICENSE            GPL-3.0
```

---

## ⚒️ Forging the weapon (build)

> For developers. Players: get the [latest release](https://github.com/johnatan28/GabrielRecomp/releases/latest) instead.

<details>
<summary><b>Prerequisites</b></summary>

- Windows 10/11 x64
- Visual Studio 2022 (MSVC, *Desktop development with C++*) and CMake
- Python 3.10+ with `capstone` (`py -3 -m pip install capstone`)
- Git
- Your own dump of *Van Helsing* (Xbox, VU-041)

</details>

<details>
<summary><b>Pipeline (current state)</b></summary>

```bash
git clone https://github.com/johnatan28/GabrielRecomp.git
cd GabrielRecomp
git clone https://github.com/sp00nznet/xboxrecomp.git tools/xboxrecomp
git -C tools/xboxrecomp checkout 37b61d589168adee3680fabd51805ee81427bf07
git -C tools/xboxrecomp apply ../patches/xboxrecomp-local.patch   # see tools/patches/README.md

# put default.xbe + data/ + media/ from YOUR disc into game/
cd tools/xboxrecomp
py -3 -m tools.xbe_parser   ../../game/default.xbe --json ../../game/default_analysis.json
py -3 -m tools.disasm       ../../game/default.xbe -v          # every code section, ~3 min
py -3 -m tools.func_id      ../../game/default.xbe -v
py -3 -m tools.abi_analysis ../../game/default.xbe -v
py -3 -m tools.recomp       ../../game/default.xbe --game-name "Van Helsing" --all --split 250 --gen-dir ../../src/recomp/gen
cd ../..

# build (Visual Studio 2022, x64) and run from the repo root
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
build\Release\GabrielRecomp.exe
```

`scripts\run-dev.bat` runs it with the bring-up flags that reach gameplay. Renderer options
(environment variables):

| Variable | Effect |
|---|---|
| `VH_SCALE=2` | internal resolution ×2 (1–4; 1 = original 640×480) |
| `VH_VSYNC=1` | present with vsync |
| `VH_ASPECT=native` | experimental title-native 16:9 with the D3D11 presenter; also available in the options window. Original 4:3 remains the default. Movies, menus, the first level, the Hyde fight and the start of the first mission were checked on the Europe/Australia copy; the rest was not. |
| `VH_READBACK=wait` | wait for the frame's copy into guest memory, as up to 0.1.3. By default a copy the GPU has not reached is skipped until it has. `sync` copies the current frame at once |
| `VH_FRAME_QUEUE=1` | frames that may wait for the GPU (1–3, default 2): fewer answers the pad sooner, more hides uneven frames |
| `VH_GPU=default` | on a PC with two GPUs, take the one Windows hands out instead of the fast one; `warp` = Microsoft's software renderer, to compare pictures |
| `VH_GPU_TIME=1` | add the GPU's time and the frames in its queue to the ten-second stats |
| `RECOMP_WINDOW_STATS=1` | show the frame rate and the draw count in the window title |
| `VH_D3D_DEBUG=1` | log Direct3D validation messages (needs the Windows optional feature *Graphics Tools*) |
| `VH_PRESENT=toolkit` | let the toolkit window present instead of the renderer's swap chain |
| `VH_RENDERER=cpu` | toolkit CPU rasteriser instead of Direct3D 11 (slow, for comparison) |
| `VH_NO_RC=1` | skip the register combiners (stage 0 × diffuse), for comparison |

`-DVH_PROFILE_SYMBOLS=ON` at configure time writes a PDB for `scripts/prof.py` (sampling profiler).

</details>

---

## 🔍 The quarry

<details>
<summary><b>Known facts about the target binary</b></summary>

| Field | Value |
|---|---|
| Title | Van Helsing |
| Title ID / serial | `56550029` / **VU-041** (the tested XBE has region mask `0x7`; this is not a disc edition name) |
| Build | 2004-03-16, `c:\van\src\build\xbx\release\van.exe` |
| XDK | **5788** (XAPILIB, D3D8, XBOXKRNL, LIBCMT, XMV, D3DX8, XGRAPHC, DSOUND) |
| Base / entry | `0x00010000` / `0x000F9F6F` |
| Code | `.text` 1.23 MB + statically linked XDK sections |
| Media | XMV movies, Xbox shaders (`.psh`/`.vsh`), DSP image, `*.GRP.bin` archives |
| Retail disc references (compatibility unverified) | [Europe/Australia](http://redump.org/disc/19506/) · [USA](http://redump.org/disc/39029/) |

</details>

---

## ☕ Buy me a coffee

GabrielRecomp is free and always will be: nothing is locked behind a donation, and no game is sold here. If it saved you a night with your old Xbox and you want to help me keep hunting bugs, you can send a tip from anywhere in the world with PayPal (card or PayPal balance).

<p align="center">
  <img src="assets/donate-paypal-qr.png" alt="PayPal QR code: Johnatan Sales" width="220"><br>
  <sub>Scan with your phone's camera or the PayPal app.</sub>
</p>

Starring the repo, testing on your PC and sending bug reports with logs help just as much. Thank you!

---

## 🤝 Contributing

Hunters are welcome. Read [CONTRIBUTING.md](./CONTRIBUTING.md) first — the clean-room rules are not optional. Good first targets: function naming evidence, runtime HLE for an XDK call, D3D8 render-state coverage, testing on your hardware.

Please follow the [Code of Conduct](./CODE_OF_CONDUCT.md). Security issues: see [SECURITY.md](./SECURITY.md).

---

## 🙏 Credits

- **[xboxrecomp](https://github.com/sp00nznet/xboxrecomp)** by sp00nznet and contributors — the static recompilation toolkit this port is built on.
- **[xemu](https://github.com/xemu-project/xemu)** and **[Cxbx-Reloaded](https://github.com/Cxbx-Reloaded/Cxbx-Reloaded)** — reference for Xbox hardware and API behaviour.
- **[Redump](http://redump.org)** — disc preservation data used to verify dumps.
- **Saffire** — for making the game in the first place.

---

## ⚖️ Legal

GabrielRecomp is an independent, non-commercial preservation and engineering project. It is **not affiliated with, endorsed by, or associated with** Universal Pictures, Universal Interactive, Vivendi Universal Games, Saffire, or Microsoft. *Van Helsing* and all related names and marks belong to their respective owners. Xbox is a trademark of Microsoft.

The code in this repository is licensed under the **GNU General Public License v3.0** — see [LICENSE](./LICENSE).

<div align="center">
<br>
<sub>🗡️ Made by a fan, for the fans of Transylvania's finest monster hunter.</sub>
</div>
