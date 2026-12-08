# Hunter's Lodge launcher and Spanish opt-in

## Contract

- Standalone and `--options` show the same native launcher. `--prepare` and direct `--game/--data` retain their existing headless contract for RecompLauncher.
- Display settings and the new `[game]` and `[launcher]` sections share the data-root `settings.ini`. Save Options writes them without preparing or running the game. Restore Defaults resets controls; Save or Play persists them.
- `language=es` is the only Spanish opt-in. The launcher passes `VH_GAME_LANGUAGE=es` to its child unless the user supplied that variable. The Europe/Australia host handles it before guest initialization, and both individual and bulk EEPROM queries return Spanish (5). The USA/741 host and the default remain English (1). No copy files are translated, modified, or included in the package.
- The ambience and cue streams are opt-in, independent, and launcher-only. The 32-second fireplace recording and 2x leather backdrop are CC0, embedded in the launcher, and credited in `launcher/ASSET-CREDITS.txt`; no new runtime dependencies or game assets. Keep playback active while an owned modal picker is foreground and during asynchronous setup; resolve the foreground window through `GA_ROOTOWNER`, resample on `WM_ENTERIDLE`, and poll every 250 ms only while a picker is open so an open picker does not keep playing after alt-tab. Stop before process handoff. WinMM playback copies the validated PCM once per activation (O(n) time and memory for n samples), with no processing in the paint handler. Lifecycle tests use a fake audio sink and do not replace perceptual validation on a real device.
- The original VH crest ships as a multi-size Win32 icon, shared by the window and Explorer. The backdrop is cached once per window and bypassed in system high-contrast mode. Native controls, focus indicators and flat control backgrounds remain in place.

## Test layers

- `python -m unittest discover -s harness/tests -p test_stub_options.py` drives a hidden native Win32 window and simulated child, including configuration persistence, modal-dialog focus changes with `WM_ENTERIDLE` and a live timer while the owner remains disabled, installation audio state, unsupported language fallback, and RecompLauncher argument compatibility.
- `harness/tests/launcher_language_probe.c` links the real patched `kernel_xbox.c` with unused functions discarded (`-ffunction-sections -fdata-sections -Wl,--gc-sections`). Includes: toolkit `src/kernel`, `src` and `include`; flags: `-std=c11 -fms-extensions -DWIN32_LEAN_AND_MEAN`. It exercises the EEPROM interface without booting an XBE.
- `harness/tests/menu_audio_probe.c` checks the two distinct, bounded cues. `test_launcher_resources.py` reads the exact PE without executing code and checks icon sizes, backdrop format, PCM duration, levels and seam. Neither opens an audio device.
- A native window capture verifies the first-run view. `hunters-lodge-fireplace.wav` is a WAV wrapper around the exact embedded PCM for review.

## Release gate

Do not put the new stub over an old installation and expect Spanish to work; the rebuilt European host object and SDK are required. The package build ID changes and setup rebuilds the cached executable. Confirm audible launcher playback on a real output device, then verify Spanish menu text, one voiced cutscene and gameplay dialogue on a disposable, isolated European installation. Compare with the default and confirm the USA profile stays in English. None of these checks lifts the harness safety stop for direct host gameplay.
