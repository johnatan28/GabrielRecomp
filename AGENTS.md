# AGENTS.md — Guide for AI coding agents & contributors (`GabrielRecomp`)

**GabrielRecomp** is a static recompilation of **Van Helsing (2004)** for the **original Xbox**
(worldwide release **VU-041**, Title ID `56550029`, XDK **5788**) into a native Windows program,
built on [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp).

## 1. Clean-room rules (mandatory)

1. Never commit game files: ISOs/XISOs, `default.xbe`, `stats.xbe`, `data/`, `media/`, BIOS/EEPROM, keys.
2. Never commit generated C from the recompiler (`generated/`, git-ignored) or build outputs.
3. Never commit toolkit checkouts (`tools/xboxrecomp/`, `tools/XboxXBERecomp/`, git-ignored).
4. No XDK headers/libs or leaked source. Use public docs, xemu/Cxbx-Reloaded/xboxrecomp, and evidence.
5. Evidence first: before naming a function or adding an override, verify the guest address against
   the XBE (disassembly, runtime log). Record findings in `context/`.
6. Before every commit: `git status --short` must list nothing under `game/`, `generated/`, `tools/`, `build*/`.

## 2. Context to read first

- `context/00-project-context.md` — platform decision, dump facts, toolkit choice, pipeline numbers.
- `context/01-roadmap.md` — phases and current step.
- `context/03-boot-notes.md` — every boot attempt, where it stopped and why.
- `context/05-recomplauncher.md` — launcher contract and what the exe must implement.

## 3. Pipeline (run from `tools/xboxrecomp`)

```bash
py -3 -m tools.xbe_parser   ../../game/default.xbe --json ../../game/default_analysis.json
py -3 -m tools.disasm       ../../game/default.xbe -v              # all code sections (lifts the XDK too); ~3 min; log to a file
py -3 -m tools.func_id      ../../game/default.xbe -v
py -3 -m tools.abi_analysis ../../game/default.xbe -v               # mandatory before recomp
py -3 -m tools.recomp       ../../game/default.xbe --game-name "Van Helsing" --all --split 250 --gen-dir ../../src/recomp/gen
```

Build from the repo root (VS2022 x64, ~8 min — run it in the background):
`cmake -S . -B build -G "Visual Studio 17 2022" -A x64 && cmake --build build --config Release --parallel`.
Run `build\Release\GabrielRecomp.exe` from the repo root (it reads `game\default.xbe`). Bring-up flags:
`RECOMP_WATCHDOG_SECS=20 RECOMP_PB_EXEC=1 RECOMP_VBLANK=paced RECOMP_AC97_READY=1 RECOMP_FB_WINDOW=1`.
Log every boot in `context/03-boot-notes.md`.

- The analysis JSON must be named `<xbe stem>_analysis.json` beside the XBE.
- Outputs land in the toolkit's `tools/<step>/output/`; record the numbers in `context/`.

## 3b. Bug-work harness (`harness/`, read `harness/README.md`)

Work on bugs through the harness instead of ad-hoc boots; it is the source of "reproduced / fixed / verified":

```bash
py -3 harness/vh.py status                       # exe stale vs src/? game already running?
py -3 harness/vh.py triage logs/last-run.log     # what is wrong in a playtest log (add --save NAME to keep it)
py -3 harness/vh.py bug list                     # registry: harness/bugs/VH-NNN.toml
py -3 harness/vh.py bug verify VH-007            # repro scenario + detectors on the real exe -> run id
py -3 harness/vh.py run boot-menu | continue-save
py -3 -m unittest discover -s harness/tests      # the harness's own tests
```

Rules: never say "fixed"/"verified" without a run id (`bug status ... verified --run <id>` enforces a COMPLETED real run of that bug's
detectors); BLOCKED/PARTIAL are not passes; a visual/audio bug also needs a human's word (`needs_human`). The harness never
touches your real save, kills only the process it started, and refuses to run while another `GabrielRecomp.exe` is alive.
Evidence lands in `logs/harness/` (git-ignored). Files under `harness/` are tooling: no game data, no generated code.

## 4. Conventions

- English for code, commits, issues and docs in the public repo.
- Conventional Commits (`feat(d3d8): …`, `fix(kernel): …`, `docs: …`).
- No releases/tags until the maintainer says the build is ready.
- Enhancements (widescreen, FPS, resolution) are options; original behaviour is the default.
