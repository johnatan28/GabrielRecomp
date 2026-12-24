#ifndef VH_DEVICE_POLICY_H
#define VH_DEVICE_POLICY_H

#include <string.h>

/* Which adapter to ask Windows for (VH_GPU). On a laptop the system default is often the integrated one. */
enum { VH_GPU_FAST, VH_GPU_SYSTEM, VH_GPU_WARP };

/* What to do when the copy of the picture for guest memory is still in the GPU's queue (VH_READBACK, VH_NO_READBACK). */
enum { VH_READBACK_SKIP, VH_READBACK_WAIT, VH_READBACK_SYNC, VH_READBACK_OFF };

static int vh_gpu_choice(const char *v)
{
    if (v && !_stricmp(v, "default")) return VH_GPU_SYSTEM;
    if (v && !_stricmp(v, "warp")) return VH_GPU_WARP;
    return VH_GPU_FAST;
}

static int vh_readback_mode(const char *v, int off)
{
    if (off) return VH_READBACK_OFF;
    if (v && !strcmp(v, "sync")) return VH_READBACK_SYNC;
    if (v && !strcmp(v, "wait")) return VH_READBACK_WAIT;
    return VH_READBACK_SKIP;
}

/* Back buffers of the swap chain. The screen holds one for a whole refresh, so with two, a frame that misses a refresh waits
 * for the next one, VSync or not: in fullscreen at 60 Hz a GPU that needed 20 ms gave 30.0 fps, and 48 with three. */
enum { VH_BACK_BUFFERS = 3 };

/* How many finished frames may wait for the GPU (VH_FRAME_QUEUE, 1-3). Two, as waiting for the copy allowed up to 0.1.3;
 * Windows' own three showed a frame of lag more on a busy GPU and the same speed. */
static unsigned vh_frame_queue(const char *v)
{
    return v && v[0] >= '1' && v[0] <= '3' && !v[1] ? (unsigned)(v[0] - '0') : 2u;
}

#endif
