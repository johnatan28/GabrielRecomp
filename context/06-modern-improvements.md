# Modern improvements (plan, after the bug fixes)

Requested by Johnatan, 2026-12-04: "after these things are fixed, improve the textures, HD if possible, resolution upscaling, etc.
Modern improvements, as long as they are viable." Nothing here is started except where marked. Order matters: **bugs first**
(`py -3 harness/vh.py bug list`), because a sharper image makes shadow and texture bugs more visible, and any renderer change
must keep the harness scenarios green.

Facts this plan rests on (from `src/gpu/d3d11_backend.c` and the boot notes, not guesses):
- Rendering is our own D3D11 back end on the NV2A pushbuffer executor. Guest textures are decoded and cached by address / size /
  format plus a sparse content hash (header comment, lines 14-20).
- `VH_SCALE=N` (1-4) already renders **every** surface at N times its size, including the game's 126x126 shadow-map target.
  `scripts/run-dev.bat` has it commented out, so players run at 1x (640x480 stretched). Boot notes: "2x = 1280x960, no fps cost".
- Samplers are trilinear (`MIN_MAG_MIP_LINEAR`, `sampler_state()`), no anisotropy.
- Present is a flip-model swap chain, letterboxed on the GPU, 60 Hz paced (30 -> 60 fps already done).

| # | Improvement | Viability | Cost / risk | Status |
|---|---|---|---|---|
| 1 | Internal resolution 2x-4x (`VH_SCALE`) on by default | **Viable now**, exists | Measure fps and look for effects that assume 640x480 (readback downsample, uploads). Harness profiles `hd2`/`hd3` + scenario `mission1-save` compare it | In test (results below) |
| 2 | Shadow sharpness | Comes with #1 (the shadow map scales too); beyond that needs the game's shadow filter | If #1 is not enough: a PCF/soften pass is a shader change | Depends on #1 |
| 3 | Anisotropic filtering 8-16x | **Viable**, small change in `sampler_state()` | Low. Check UI and render-to-texture samplers keep point/linear | Not started |
| 4 | Post anti-aliasing (FXAA/SMAA) in the present pass | **Viable** | Low-medium; softens the HUD unless the HUD is drawn after. SSAA from #1 already removes most jaggies | Not started |
| 5 | HD texture replacement (hash-keyed pack, loaded from a local folder) | **Viable with work**: hook where textures are uploaded, key by the existing content hash, load PNG/DDS from disk | Medium-high. Must skip render targets, palette (P8) and cube/volume textures; mip chains; keep the hash stable. Replacement packs are game-derived art: **never in git**, local only (clean-room rule) | Design only |
| 6 | AI-upscaled texture pack (generate #5's content) | **Viable offline**: dump textures (`VH_TEX_LOG` is a start), upscale with an ESRGAN-class model, write into the pack | Slow, needs per-texture review (alpha, normal-like data, UI). Quality varies | After #5 |
| 7 | Widescreen (16:9) | **No free path**: the toolkit's widescreen video flag (`RECOMP_VIDEO_WIDESCREEN=1`) changes nothing the game draws (title, HUD and village identical, mean pixel diff 0.06), and the XBE has no 4/3 float constant to patch (aspect comes from the 640x480 surface at runtime). A real Hor+ view would need a wider render target plus projection/HUD patches | High. Meanwhile `VH_ASPECT` removes the bars (blur / zoom / stretch) | Bars: done. Real 16:9: research |
| 8 | Better audio (reverb/DSP emulation, hi-fi resampling) | **Viable but large**: the DSP is a passthrough stub (`[APU] DSP GP/EP initialized (STUBBED)`) | High. Do after VH-005 / VH-009 are understood, since the same mix path is involved | After bugs |
| 9 | Frame pacing / hitch counter, borderless fullscreen, vsync options | **Viable** | Low. The hitch counter is also what VH-008 needs | Hitch counter first |
| 10 | >60 fps (interpolation / uncapped) | **Not recommended**: game logic is paced to 60 Hz (`RECOMP_VBLANK_HZ=240` is a benchmark switch, not game timing) | - | Rejected |

Suggested order: (1) -> (3) -> (9 hitch counter) -> (4) -> (5) -> (6) -> (7 research) -> (8).

Each step ships behind a switch (env var, then a setting), has a harness scenario/profile that proves it does not break gameplay
(crash/ICALL/bugcheck/fps checks) and a before/after screenshot set for a human to judge (image quality is a human verdict).

## Results of the first measurements
Scenario `mission1-save` (village at the start of mission 1, seed = Johnatan's own in-game save, same monkey input), 200 s each:

| Profile | Internal res | fps median | p10 | min | Verdict |
|---|---|---|---|---|---|
| dev | 1x (640x480) | 59.9 | 54.4 | 51.4 | COMPLETED (run ...224054-mission1-save-second) |
| hd2 | 2x (1280x960) | 59.8 | 56.5 | 53.5 | COMPLETED (run ...224429-mission1-save-hd2) |
| hd3 | 3x (1920x1440) | 59.4 | 54.4 | 52.1 | COMPLETED (run ...224751-mission1-save-hd3) |

- **No measurable fps cost** up to 3x on this machine, and no crash, bugcheck or wild ICALL. One run each: differences of a few tenths of an fps are noise.
- **Not judged:** whether shadows look better. The monkey input leaves the camera and enemies in different places in each run, so the
  screenshots cannot be compared fairly (`logs/harness/evidence/mission1-1x-2x-3x-t100.png`). The only like-for-like frame, the title
  menu at 45 s, shows the 2x text clearly sharper (`shadow-1x-vs-2x.png`). The shadow verdict is Johnatan's: desktop shortcut
  "Van Helsing - Jogar 2x HD" (`vh.py play --profile hd2`).
- Shadows at 1x are the likely cause of the blocky shadow edges in his screenshot (the session ran at 1x). 2x/3x enlarge the 126x126
  shadow-map too, but only to 252/378 px: sharper, not sharp.


## 2026-12-05: the 2x shadows, and what changed in the exe

Johnatan played the "2x HD" shortcut: textures good, **all ground shadows solid black with hatched edges** (VH-011).
- Cause found by bisection in the same village spot (near-black share of the lower frame: 1x 0.1%, 2x 35%, 2x with no readback 35%,
  2x with the old combiner path 35%, 2x with CPU vertex shaders 33-35%, **2x with targets under 256 px kept at 1x 0.2%**): scaling
  the game's 126x126 shadow-map target breaks it. Why a 252x252 shadow map samples as black is not understood yet.
- Workaround in `src/gpu/d3d11_backend.c`: `VH_SCALE_MIN` (default 256, 0 = scale everything): a target smaller than that on both
  sides stays 1x. Shadows therefore keep the original resolution at any scale; everything else is scaled.
- Side effect of the bug: fps collapsed too (control p10 21 fps vs 47 fixed in the monkey runs).
- New: `VH_RES=720p|1080p|1440p|4k` (whole scales of 480 lines, 6x max = 3840x2880) next to `VH_SCALE=1..6`. Desktop shortcut
  "Van Helsing - Escolher resolucao" asks for it. The window itself is already resizable and letterboxed 4:3; F11 = borderless.
- Not done: sharper shadows (needs the root cause above), widescreen.

## 2026-12-05: black bars

`VH_ASPECT=fit|blur|zoom|stretch` (`vh.py play --aspect`, asked by the "Escolher resolucao" menu). Measured in a 2560x1369 window:
`fit` 735 fully black columns (the original), the other three 0. `blur` keeps the 4:3 picture sharp and untouched in the middle and puts
a blurred copy of the frame behind it (nothing cropped or stretched); `zoom` crops the top and bottom (the character's feet and part
of the HUD go); `stretch` widens everything. Default stays `fit` (original behaviour is the default, AGENTS.md).
