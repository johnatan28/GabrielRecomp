# RecompLauncher readiness

`recomplauncher.json` is in the repo root and validates against
`https://recomplauncher.com/schema/recomplauncher.json` (draft-07, 0 errors, 2026-11-29).
**It is a contract for the future exe, not functional yet** — nothing below is implemented.

## Contract assumed

- Input `game`: an `.iso`/`.xiso` of Van Helsing (Xbox, VU-041), checked with `xdvdfs: default.xbe`.
  Original Xbox titles have no ID check in the launcher, so `default.xbe` is the only available check.
- `dumps`: Redump disc 19506 (VU-041): size 7825162240, CRC32 d4127f52 (verified on redump.org).
- `prepare`: `GabrielRecomp.exe --prepare --game=<iso> --data <data>`: windowless, prints
  `progress <0..1> <text>`, extracts the disc into `{data}/game`, runs the recomp pipeline and builds the
  game code on the player's PC (generated code can never be shipped). `done`: `{data}/game/default.xbe`.
- `start`: `GabrielRecomp.exe --game=<folder> --data <data>`.
- Saves in `{data}/saves`, logs in `{data}/logs` (keep the last few runs).

## Pending before a listing

- Implement `--prepare`, `--game` (file or folder), `--data` in the exe; without them, behave as before.
- On-PC build path (bundled compiler, or a prebuilt runtime + a generated-code DLL compiled locally).
- No self-update when `RECOMPLAUNCHER=1`.
- Release zip `GabrielRecomp-vX.Y.Z-windows-x64.zip` with `recomplauncher.json` at its top.
- Controllers through SDL/XInput with remapping; settings in a commented TOML/INI.
- Consider Recomp Achievements (https://github.com/elripalda/RecompAchievements).

## Uncertain

- Whether the launcher's `xdvdfs` check handles a full Redump ISO (with video partition) and an XISO
  equally; verify with the launcher's Developer tab once an exe exists.
