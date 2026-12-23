#include <assert.h>
#include "vh_device_policy.h"

int main(void)
{
    /* No choice, or one this build does not know: the fast adapter, never the slow software one. */
    assert(vh_gpu_choice(NULL) == VH_GPU_FAST);
    assert(vh_gpu_choice("") == VH_GPU_FAST);
    assert(vh_gpu_choice("nvidia") == VH_GPU_FAST);
    assert(vh_gpu_choice("warpish") == VH_GPU_FAST);
    assert(vh_gpu_choice("default") == VH_GPU_SYSTEM);
    assert(vh_gpu_choice("Default") == VH_GPU_SYSTEM);
    assert(vh_gpu_choice("warp") == VH_GPU_WARP);
    assert(vh_gpu_choice("WARP") == VH_GPU_WARP);

    /* What ships is what the lab measured: a busy copy is skipped, not waited for. */
    assert(vh_readback_mode(NULL, 0) == VH_READBACK_SKIP);
    assert(vh_readback_mode("nonblocking", 0) == VH_READBACK_SKIP);
    assert(vh_readback_mode("anything", 0) == VH_READBACK_SKIP);
    assert(vh_readback_mode("wait", 0) == VH_READBACK_WAIT);
    assert(vh_readback_mode("sync", 0) == VH_READBACK_SYNC);
    assert(vh_readback_mode("sync", 1) == VH_READBACK_OFF);
    assert(vh_readback_mode(NULL, 1) == VH_READBACK_OFF);

    /* Two: what waiting for the copy allowed up to 0.1.3. Windows' own three adds a frame of lag on a busy GPU and no speed. */
    assert(vh_frame_queue(NULL) == 2);
    assert(vh_frame_queue("") == 2);
    assert(vh_frame_queue("0") == 2);
    assert(vh_frame_queue("4") == 2);
    assert(vh_frame_queue("10") == 2);
    assert(vh_frame_queue("1") == 1);
    assert(vh_frame_queue("3") == 3);

    /* The screen keeps one for a whole refresh: with two, a frame that misses it halves the frame rate. */
    assert(VH_BACK_BUFFERS >= 3);
    return 0;
}
