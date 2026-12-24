#include <assert.h>
#include "vh_raster_policy.h"

int main(void)
{
    /* Culling off keeps both sides whatever the other registers say. */
    assert(vh_cull_side(0, 0x0404) == VH_CULL_NONE);
    assert(vh_cull_side(0, 0x0405) == VH_CULL_NONE);
    /* The inventory's weapon preview: enabled, BACK (VH-010). */
    assert(vh_cull_side(1, 0x0405) == VH_CULL_BACK);
    assert(vh_cull_side(1, 0x0404) == VH_CULL_FRONT);
    assert(!vh_front_is_ccw(0x0900) && vh_front_is_ccw(0x0901));
    assert(!vh_front_is_ccw(0));                    /* never programmed: D3D's default, clockwise */

    /* The projected shadow: ZBIAS 2 = factor -0.5, units -2 (VH-006). */
    assert(vh_depth_bias(-2.0f, 16777215.0f) == -2);
    assert(vh_depth_bias(-2.0f, 65535.0f) == -512);  /* a step of a 16-bit surface is 256 of ours */
    assert(vh_depth_bias(-0.0f, 16777215.0f) == 0);
    assert(vh_depth_bias(1e30f, 16777215.0f) == 16777215 && vh_depth_bias(-1e30f, 16777215.0f) == -16777215);
    assert(vh_depth_bias(NAN, 16777215.0f) == 0 && vh_depth_bias(INFINITY, 16777215.0f) == 0);
    /* Same offset on screen at any internal resolution. */
    assert(vh_slope_bias(-0.5f, 1) == -0.5f && vh_slope_bias(-0.5f, 4) == -2.0f);
    assert(vh_slope_bias(NAN, 4) == 0.0f);
    return 0;
}
