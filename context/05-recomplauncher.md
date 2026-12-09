# RecompLauncher readiness

`recomplauncher.json` is in the repo root and validates against
`https://recomplauncher.com/schema/recomplauncher.json` (draft-07, 0 errors, 2026-11-29).
Re-validate after any change to the manifest.

## Contract

- Input `game`: an `.iso`/`.xiso` of Van Helsing (Xbox, VU-041), checked with `xdvdfs: default.xbe`.
- `prepare`: `GabrielRecomp.exe --prepare --game=<iso> --data <data>`, windowless. It runs
  `runtime\python\python.exe runtime\prepare\prepare.py`, extracts the disc into `{data}/game`, builds the
  game code on the player's PC with the bundled toolchain and writes `{data}/build/prepared.json` last.
  `done`: that file. Generated code is never shipped.
- `start`: `GabrielRecomp.exe --options --game={data}/game --data {data}`. Play opens the options window (video, game language, audio); its Play button runs `{data}\build\GabrielRecomp-game.exe`.
- Saves in `{data}/saves`, logs in `{data}/logs`.
- Release zip `GabrielRecomp-vX.Y.Z-windows-x64.zip` (built by `launcher/package.py`) with
  `recomplauncher.json` at its top. The zip holds no game code and no game files.
- No `dumps` entry: the USA copy tested locally is an XISO, not the full Redump #39029 image, so no
  full-image match is advertised.

## Status

- Implemented: `--prepare`, `--game`, `--data` and the start path (`src/stub/vh_stub.c`, `launcher/prepare.py`).
- Verified earlier (E2E 06/12, per MEMORIA.md): clean zip and the user's 741 ISO through the hidden window; Ready in 322 s.
- Not verified with the current zip: the full flow inside RecompLauncher (Play, saves, logs), and a human check
  of the install window and of the built game.
- Not done: developer account and submission at `recomplauncher.com/submit`.

## Uncertain

- Whether the launcher's `xdvdfs` check accepts a full Redump ISO (with video partition) and an XISO equally;
  check it in the Developer tab of RecompLauncher.
