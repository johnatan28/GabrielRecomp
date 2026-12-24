# Local patches on top of xboxrecomp

`tools/xboxrecomp` is a git-ignored checkout of
[sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp). GabrielRecomp needs a small
addition that is not upstream yet, kept here as a patch.

| Patch | Based on | What it adds |
|---|---|---|
| `xboxrecomp-local.patch` | `37b61d589168adee3680fabd51805ee81427bf07` | `nv2a_pb_set_sw_method_hook()` — the NV2A executor calls a project handler for D3D software methods (`NO_OPERATION` with a value); `xbox_GuestKeSetEvent()` — set a guest KEVENT from host code. Executor performance: per-batch post-transform vertex cache in `raster_batch_program` (a repeated index copies the first result), cached `RECOMP_PB_EXEC_VERBOSE` getenv in `draw_primitive`, one `xbox_VblankAckHeld()` clock read per ack pass. A kickoff's flush request (PFB `0x100410`) is answered at the walk's next command instead of within 256, and the software depth buffer is not cleared while a back end draws. `Nv2aSurface` tells a back end where the clip starts (`clip_x`, `clip_y`) and what a clear covers (`clear_x0`..`clear_y1`, `SET_CLEAR_RECT`). Framebuffer window (`fb_present.c`): `xbox_FramebufferWindowHwnd()`, `xbox_FramebufferWindowSetExternal()` / `xbox_FramebufferWindowExternalReady()` — a project renderer presents on the window with its own swap chain while the window keeps input, title and dumps; the title bar is the title's name, and `RECOMP_WINDOW_STATS=1` adds the frame rate and the draw count. Combiner interface for back ends (`nv2a_backend.h`: `Nv2aVertexEx`, `Nv2aBatch.ex/stages/combiner/fog_color/clip_plane_mode`, extended `Nv2aTexture`), P8 palettes in `nv2a_backend_decode_texture`. Fixed-function fog coordinate (`SET_FOG_GEN_MODE`) and unlit specular in `ffp_vertex`. OHCI: device plug waits `RECOMP_USB_PLUG_MS` (500) of stable driver state (fixes a boot-time stack overflow). `KeConnectInterrupt` log names the KINTERRUPT. APU: the stereo mixdown follows the DSMIXBIN layout (`RECOMP_APU_MIXDOWN=xbox`, the default; `=evenodd` keeps the old rule, which sent the LFE bin, heard as hiss, to the right ear only), `RECOMP_APU_BIN_STATS` per-bin RMS, `RECOMP_AUDIO_DEV_RAW` device-side capture and an `[XA2]` drop counter; `RECOMP_APU_MIXDOWN=<bin>:<left>:<right>,...` with `RECOMP_APU_XTALK=<gain>:<pole>:<delay>` mixes the bins the way a title's own DSP programs do (measured gains, `x` before a bin = through the crosstalk canceller). Polygon offset registers (`SET_POLYGON_OFFSET_FILL_ENABLE`, scale factor, bias) in `Nv2aRenderState`. `RECOMP_VBLANK_PRIO=<Win32 priority>` for the timer and vblank-ack threads (15 = time critical; unset or 0 = normal). `RECOMP_APU_PRIO=<Win32 priority>` does the same for the APU frame thread, which makes the sound. |

Apply after every fresh clone or reset:

```bash
git clone https://github.com/sp00nznet/xboxrecomp.git tools/xboxrecomp
git -C tools/xboxrecomp checkout 37b61d589168adee3680fabd51805ee81427bf07
git -C tools/xboxrecomp apply ../patches/xboxrecomp-local.patch
```

Without it the build fails to link (`nv2a_pb_set_sw_method_hook`, `xbox_GuestKeSetEvent`).
Plan: send it upstream as a PR so the patch can go away.
