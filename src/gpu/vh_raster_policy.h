#ifndef VH_RASTER_POLICY_H
#define VH_RASTER_POLICY_H
#include <math.h>
#include <stdint.h>

/* What the NV2A's face culling and polygon offset registers mean to a D3D11 rasterizer state. */

enum { VH_CULL_NONE, VH_CULL_FRONT, VH_CULL_BACK };

/* SET_CULL_FACE_ENABLE and SET_CULL_FACE: the side to drop. FRONT_AND_BACK (0x408), which D3D8 cannot ask for, counts
 * as BACK. */
static int vh_cull_side(uint32_t enable, uint32_t face)
{
    return !enable ? VH_CULL_NONE : face == 0x0404 ? VH_CULL_FRONT : VH_CULL_BACK;
}

/* SET_FRONT_FACE: a front face winds counter-clockwise on screen (0x901) or clockwise (0x900, D3D's default). */
static int vh_front_is_ccw(uint32_t front_face)
{
    return front_face == 0x0901;
}

/* SET_POLYGON_OFFSET_BIAS, in steps of a depth buffer whose largest value is `depth_max`, as steps of this back end's
 * 24-bit one. Zero for a value that is not a number. */
static int32_t vh_depth_bias(float units, float depth_max)
{
    const float full = 16777215.0f;
    if (!isfinite(units)) return 0;
    if (depth_max > 1.0f) units *= full / depth_max;
    if (units > full) units = full;
    if (units < -full) units = -full;
    return (int32_t)lroundf(units);
}

/* SET_POLYGON_OFFSET_SCALE_FACTOR multiplies the depth slope per console pixel; at `scale` times the resolution a real
 * pixel covers 1/scale of one, and so does its slope. */
static float vh_slope_bias(float factor, unsigned scale)
{
    return isfinite(factor) ? factor * (float)scale : 0.0f;
}

#endif
