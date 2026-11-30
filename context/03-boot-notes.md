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
