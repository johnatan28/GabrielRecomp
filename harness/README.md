# harness/ - bug-work harness for GabrielRecomp

> **SAFETY STOP:** Real launches through `run`, `bug verify`, `session start` and `play` are blocked.
> `RECOMP_SAVE_DIR` redirects title-save paths but does **not** establish isolation of partition images:
> `src/main.c` now passes optional `RECOMP_PARTITION_ROOT` to `xbox_path_init`; old binaries still pass NULL.
> The harness sets a separate per-run/session root, but this alone does not establish full write isolation.
> Do not launch the game via shortcuts, scripts, the executable, or an old control build either. The harness
> gate does not protect those other paths. A source change, executable timestamp, environment variable or
> copied save alone is not proof of isolation. Validate the exact binary and all storage paths before lifting
> the gate. Offline analysis remains available. Tests patch the gate only in-process for fake children (L0).

Turns "play, look at a log, guess" into: **reproduce -> measure -> judge -> record evidence**, with the
judging done by code (deterministic checks), not by whoever ran the game. Stdlib Python only
(`py -3`, tomllib needs >= 3.11; Pillow is optional, used for screenshot checks).

It covers the *bug loop*. Re-running the recompilation pipeline (parse -> disasm -> lift -> build) from
scratch is a different job, done by the separate `recomp-engine` project; this harness starts from a built exe.

## Standalone partition probe (not a game test)

From an x64 MSVC developer prompt, compile in a disposable build directory. Set `REPO` to this repository
and use the current toolkit checkout; the probe links the real `kernel_path.c`, with only logging and symbolic
link lookup stubbed. For example (cmd.exe):

```bat
cl /nologo /D_CRT_SECURE_NO_WARNINGS /I"%REPO%\tools\xboxrecomp\src" "%REPO%\harness\tests\partition_probe.c" "%REPO%\tools\xboxrecomp\src\kernel\kernel_path.c" /Fe:partition_probe.exe /link shell32.lib shlwapi.lib
python "%REPO%\harness\tests\check_partition_probe.py" partition_probe.exe
```

The checker uses temporary fixture directories, creates six sparse partition images, checks their translated
paths and a disposable sentinel, and removes the fixtures. It does not validate the game binary, earlier
initialization, symlinks/reparse points, failures, or the other host write routes; the safety stop remains.

## Daily loop

```bash
py -3 harness/vh.py status                      # is the exe stale vs src/? is a game already running? toolkit pin?
py -3 harness/vh.py triage logs/last-run.log    # a playtest just ended: what is in that log (5 s)
py -3 harness/vh.py triage logs/last-run.log --save stutter-after-boss   # also keep a copy (last-run.log is overwritten)
py -3 harness/vh.py bug list                    # what is open, what is only "fix-unverified"
py -3 harness/vh.py bug verify VH-003           # run the bug's scenario with its detectors on the real exe
py -3 harness/vh.py run continue-save           # any scenario; evidence in logs/harness/runs/<id>/
py -3 harness/vh.py compare <runA> <runB>       # before/after a change (run ids, logs or facts.json)
py -3 -m unittest discover -s harness/tests     # the harness's own tests (~1 min)
py -3 harness/mutation_check.py                 # every mutant of the gates must be DETECTED
```

Exit codes of `run`/`bug verify`: 0 COMPLETED(_WITH_WARNINGS), 2 FAILED, 3 BLOCKED/PARTIAL/NOT_VERIFIED, 130 cancelled.

## What a run does

1. Validates the scenario contract (all problems reported at once) and refuses to start if
   `GabrielRecomp.exe` is already running (a playtest of yours) or the process table can't be read.
2. Sets `RECOMP_SAVE_DIR=<run>/save`, optionally seeded with a *copy* of a checkpoint. This does not isolate
   partition images and does not guarantee protection of real data; real launches are currently blocked.
3. Starts the exe with a **scrubbed environment**: only the profile's `RECOMP_*`/`VH_*` variables plus a small host
   allowlist. A `RECOMP_X` left in your shell cannot leak into a run.
4. Feeds input through the toolkit's `RECOMP_PAD_SCRIPT` (explicit steps + an optional seeded "monkey" generator that never
   presses Start/Back), takes screenshots at fixed times, watches the log for a stall, stops it at `duration_s`.
   Only its own process tree is killed (`taskkill /PID <pid> /T /F`), never by image name.
5. **Re-reads the log from disk**, parses facts, evaluates the checks, writes the evidence:

```
logs/harness/runs/<yymmdd-hhmmss>-<scenario>[-tag]/   (git-ignored)
  run.log  facts.json  result.json  run_manifest.json  summary.md  pad.txt  shots/  save/
logs/harness/ledger.jsonl      one line per run
logs/harness/playtests/        triage --save copies of human playtests
```

`run_manifest.json` is written on every exit path (blocked, invalid, crash, cancel): commit + dirty flag, toolkit commit,
exe size/mtime/staleness, scenario sha256, effective env (portable, no machine paths), pad sha256, ended-by, exit code,
level (`L2` = real exe, `L0` = fake in tests).

## Verdicts

`COMPLETED`, `COMPLETED_WITH_WARNINGS`, `PARTIAL`, `BLOCKED`, `FAILED`, `NOT_VERIFIED`, `CANCELLED`.
Precedence: CANCELLED > FAILED > BLOCKED > PARTIAL > NOT_VERIFIED > COMPLETED_WITH_WARNINGS > COMPLETED.

- **FAILED**: something was measured and is wrong (crash, wild indirect call, open loop, fps floor, ...).
- **BLOCKED**: it could not be measured (no fps lines, no screenshots, empty log). *Unknown is never healthy.*
- **PARTIAL**: a milestone the scenario expects (e.g. "gameplay reached") never happened. Not a pass, not a failure.
- Visual correctness is always `PENDING_HUMAN` in the manifest: automatic checks cover only objective things
  (not black, edge row vs its neighbour). Look at `shots/`.

## Checks (harness/vhlib/checks.py)

| id | fails / blocks when |
|---|---|
| `no_crash` | a `[CRASH]` block (access violation / stack overflow) |
| `no_bugcheck` (`allow=[...]`) | any `KeBugCheck(Ex)` call - the bridge logs and *returns*, so the title runs on |
| `no_wild_icall` (`max`) | `[ICALL] target ... is not code`: a function pointer/global was overwritten -> hunt the corruption |
| `no_hang` | `[WATCHDOG]` fired, or the log stopped growing (harness-detected) |
| `survives_duration` | the process exited by itself before `duration_s` (a clean exit 0 still fails) |
| `window_opened` | no framebuffer window |
| `fps_median_min`, `fps_p10_min`, `min_fps_samples` | below the value / too few `[D3D11] N fps` lines; BLOCKED with none |
| `fps_no_stall` (`below`, `min_seconds`) | fps under `below` for that long (the "stutter after the boss") |
| `fps_regression` (`max_drop_pct`) | median below the committed baseline (`vh.py baseline set <run>`); BLOCKED w/o baseline |
| `max_opens_per_file` (`value`, `ignore`) | one file opened more than `value` times: a subsystem retry loop |
| `unimpl_known` (`known`) | `RECOMP_UNIMPL` reached at a site outside the known benign list |
| `failed_opens_known` | failed file opens outside the known fresh-save set (WARN, or FAIL with `severity="fail"`) |
| `max_underruns` | SDL2 underruns / host starves (WARN by default) |
| `gpu_unhandled_max` | too many distinct unhandled NV2A methods |
| `no_offscreen_present` | `offscreen-last flips` > 0 (a shadow/reflection pass was presented) |
| `milestone` (`name`) | NOT_REACHED if the scenario's `[[milestone]]` regex never matched |
| `screenshot_not_black`, `screenshot_edge_clean` | black frames / frame-edge row differs from its neighbour (heuristic) |

Adding a check: write `c_<name>(facts, params, ctx)` returning `_r(state, detail)`, register it in `CHECKS`, add a
positive test, a negative test and (if it protects a decision) a mutant in `mutation_check.py`.

## Scenarios, profiles, bugs

- `scenarios/*.toml`: `duration_s`, `profile`, `pad`, `pad_monkey`, `save_seed`, `mute`, `screenshots_at_s`,
  `[[milestone]]` (name + log regex), `[[check]]`. Validated before running. Current: `boot-menu` (cold boot to the title
  menu, fresh save), `continue-save` (Continue from the saved checkpoint = the START of the Hyde fight (cutscene at ~70-130 s, attack tutorial ~160 s, HYDE bar ~190 s: see the run screenshots), then 190 s of monkey play that does not win it; reaches the
  title -> level sound transition, so it exercises the code path where VH-007 used to show up).
- `profiles.toml`: env sets. `dev` = `scripts/run-dev.bat`; `player` = no switches (what a double-click does); `perf`, `audio`, `hang`; `nofix` = control for VH-007 (old exe only).
  Changing a profile changes what every scenario measures.
- `bugs/VH-NNN.toml`: symptom, evidence, hypothesis (labelled as such), `repro_scenario`, `[[detector]]` checks.
  `vh.py bug verify ID` runs the repro with the detectors added. Status changes are gated by evidence:
  `verified` needs a **COMPLETED, L2 run made by `bug verify` of that bug** *and* a **control**: an older FAILED run of the
  same scenario (`--control <run id>`, the bug reproducing before the fix), or an explicit `--no-control --reason "..."`,
  because a clean run proves nothing if the scenario would also be clean without the fix. Perceptual bugs
  (`needs_human = true`) also need `--reason` saying who looked/listened; reopening needs a FAILED run;
  `fix-unverified`/`wontfix` need a reason. A bug whose scenario cannot reach the broken state carries a `repro_gap`
  and `bug verify` refuses to run it.
  Every transition is appended to the file as `[[history]]`.

## Sessions: playing by hand to produce a checkpoint

When the safety blocker is resolved, `vh.py session start NAME --seed logs/save_backup_X` is intended to keep a game alive (separate title-save directory, scrubbed env, refuses to start
beside another game); `session press NAME lup:2000 a:200 ...` feeds `RECOMP_PAD_LIVE`; `session shot NAME` captures the window
(restoring it if it opened minimized, without stealing focus); `session status NAME`; `session stop NAME [--save-as save_backup_Y]`
copies the session's save to `logs/` (never overwrites). A session is a tool, not evidence: no verdict, no manifest.
Blind play is slow: one screenshot per move, fixed camera cuts. Do not trust a session summary you did not see: the image-analysis step can return nothing; look at the shots.

**Jogar de verdade (bloqueado):** o atalho `Van Helsing - Jogar` (`harness/play.bat`, = `vh.py play`) normalmente abriria o jogo com
som e uma copia de `logs/save_backup_postboss` (`--seed` troca), sem garantir isolamento das particoes. Ao fechar, imprimiria o resumo da
sessao e guarda o save em `logs/save_backup_play_<MMDD_HHMM>` (`--save-as` escolhe o nome; nunca sobrescreve).

**Audio por canal:** `vh.py audio <wav>` procura cliques isolados por canal no WAV do mix do APU (`RECOMP_AUDIO_WAV`, perfil
`audio`) e lista trechos em que UM canal estala e o outro esta limpo. E uma pista, nao um veredito: um efeito ruidoso
panoramizado de um lado so tem a mesma assinatura.

**Escala interna:** perfis `hd2`/`hd3` (`VH_SCALE` 2/3). `vh.py play --profile hd2` joga em 2x; atalho "Van Helsing - Jogar 2x HD".
Cenario `mission1-save` (vila da missao 1, seed = save do johnatan de 2026-12-04) e a base dos checks de sombra/audio da missao 1.

**Cenarios da missao 1** (save do johnatan de 2026-12-04, Continue = vila): `shadow-still` (sem input, 110 s: check de sombra
deterministico, `screenshot_black_floor` com mediana), `mission1-save` (input aleatorio: o personagem pode morrer, entao nao
use checagem de preto), `mission1-audio` (mission1-save + WAV do mix + `audio_one_ear` + monitor de anel), `intro-audio`
(filme de intro inteiro + WAV). Perfis: `hd2`, `hd3`, `hd2raw` (controle do bug 2x), `res1080`, `audionh` (HRTF off).
Atalhos: "Jogar", "Jogar 2x HD", "Escolher resolucao" (`play_menu.bat`). `vh.py session start --set VAR=1` / `play --set` /
`play --res 1080p` passam variaveis RECOMP_/VH_/XBOX_ para o jogo.

**Barras pretas laterais:** o jogo e 4:3 e nao tem caminho de 16:9 (`RECOMP_VIDEO_WIDESCREEN=1` nao muda nada do que ele desenha;
medido). `VH_ASPECT=fit|blur|zoom|stretch` (`play --aspect`): `fit` = barras (padrao, original), `blur` = 4:3 nitido no meio e copia
desfocada atras, `zoom` = preenche cortando em cima/embaixo, `stretch` = preenche alargando. O menu "Escolher resolucao" pergunta.

**Piscar das sombras:** **F8 dentro do jogo** (hotkey registrada pelo `play` so enquanto o jogo esta aberto; 1 bipe = gravando, 2 = guardado,
grave = falhou), ou `vh.py mark` (atalho "Van Helsing - Marcar piscada", que agora para com `pause` se der erro) enquanto joga pelo "Jogar": grava ~3 s dos quadros que o
jogo apresentou (`VH_PRESENT_DUMP`); ao fechar o jogo o relatorio mede cada marca (`vhlib/flicker.py`: tamanho do alvo apresentado,
piscadas por bloco de 20x20, ritmo entre quadros). Cada marca de 3 s pesa ~220 MB em 1x (660 MB em 2x) e desacelera o jogo enquanto grava.

For a local shadow that the whole-frame score misses, select a fixed patch of ground and a nearby, non-overlapping control patch in the
same clip (native frame coordinates, exclusive right/bottom edges). `flicker-roi` needs Pillow and emits JSON with per-frame contrast and
abrupt changes (`--threshold`, default 8 grayscale levels). Use clips with comparable framing and inspect the frames: a camera cut, a
moving object or local lighting can also cause a jump. Coordinates apply to the predominant frame size; other sizes are listed as skipped,
and comparisons never bridge a skipped or missing frame. No consecutive frame pairs is an error, not a clean result.

```bash
py -3 harness/vh.py flicker-roi logs/harness/sessions/p1205_1135/dump/mark07 --region 260 870 420 955 --control 220 810 460 866
```

## What this does NOT prove

- A COMPLETED run proves the listed checks passed in that run on that exe, not that the game is bug-free.
  A bug with no detector (VH-001 music, VH-005 crackle) can only be closed by a human.
- A control needs an exe from BEFORE the fix: `bash harness/build_control.sh <commit>` builds it in
  `logs/harness/control-<commit>/` (source via `git archive`, toolkit clone + that commit's patch, ~9 min; touches nothing
  in your tree), then `bug verify ID --exe <that exe> --profile nofix`. Only VH-007 has one so far: the old environment on
  the *current* exe does not reproduce it (other toolkit changes mask it), the old *build* does.
  `continue-save` loads the *start* of the Hyde fight, so bugs that happen after Hyde dies (VH-002, VH-003) or in
  mission 1 (VH-006) carry a `repro_gap` instead of a false repro.
- Monkey play is deterministic in its *inputs*; game state still depends on load timing, so two runs can differ.
- The edge-line and black-frame checks are heuristics. Gameplay milestones come from log proxies (a music bank opened),
  documented in each scenario.
- It never fetches game data, never commits, and never touches `src/`, `tools/` or the toolkit (clean-room rules in AGENTS.md).

## Layout

```
vh.py                CLI
vhlib/logparse.py    log -> facts (pure, fixture-tested against the real emitter formats)
vhlib/checks.py      facts + ctx -> check results -> verdict (independent of the runner)
vhlib/runner.py      contract validation, isolation, process control, evidence
vhlib/pad.py         RECOMP_PAD_SCRIPT builder + seeded monkey generator
vhlib/bugs.py        registry + evidence-gated status changes
vhlib/status.py      status / logs inventory (read-only)
tests/               unittest; fake_game.py is a real child process printing real log formats
mutation_check.py    mutants of the gates on a temp copy; all must be DETECTED
```
