# Local patches on top of xboxrecomp

`tools/xboxrecomp` is a git-ignored checkout of
[sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp). GabrielRecomp needs a small
addition that is not upstream yet, kept here as a patch.

| Patch | Based on | What it adds |
|---|---|---|
| `xboxrecomp-local.patch` | `37b61d589168adee3680fabd51805ee81427bf07` | `nv2a_pb_set_sw_method_hook()` — the NV2A executor calls a project handler for D3D software methods (`NO_OPERATION` with a value); `xbox_GuestKeSetEvent()` — set a guest KEVENT from host code. Executor performance: per-batch post-transform vertex cache in `raster_batch_program` (a repeated index copies the first result), cached `RECOMP_PB_EXEC_VERBOSE` getenv in `draw_primitive`, one `xbox_VblankAckHeld()` clock read per ack pass. Framebuffer window (`fb_present.c`): `xbox_FramebufferWindowHwnd()`, `xbox_FramebufferWindowSetExternal()` / `xbox_FramebufferWindowExternalReady()` — a project renderer presents on the window with its own swap chain while the window keeps input, title and dumps. |

Apply after every fresh clone or reset:

```bash
git clone https://github.com/sp00nznet/xboxrecomp.git tools/xboxrecomp
git -C tools/xboxrecomp checkout 37b61d589168adee3680fabd51805ee81427bf07
git -C tools/xboxrecomp apply ../patches/xboxrecomp-local.patch
```

Without it the build fails to link (`nv2a_pb_set_sw_method_hook`, `xbox_GuestKeSetEvent`).
Plan: send it upstream as a PR so the patch can go away.
