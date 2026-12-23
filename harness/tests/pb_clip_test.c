/* What the executor tells a back end about the surface: where the clip window starts, not only its size, and what a clear
 * covers, which is the clear's own rectangle and not the clip. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nv2a_backend.h"

static uint32_t s_memory[0x4000];

ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_memory; }
uint32_t g_xbox_image_lo, g_xbox_image_hi, g_xbox_stack_base, g_xbox_stack_size;
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
void xbox_FramebufferWindowSet(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowSetAA(uint32_t sy) { (void)sy; }
void xbox_FramebufferWindowPresent(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowStart(void) {}
void xbox_FramebufferWindowFrameStats(uint32_t draws) { (void)draws; }
uint32_t xbox_Nv2aFenceWordVa(void) { return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }
int nv2a_pb_dma_walk(void) { return 1; }
int nv2a_pb_scan_in_call(void) { return 0; }
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset) { (void)offset; return NULL; }

extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
static void method(uint32_t number, uint32_t value) { nv2a_pb_exec_method(0, number, value); }

static Nv2aSurface s_seen;
static int s_clears, s_bad;
static void draw(const Nv2aSurface *s, const Nv2aBatch *b) { (void)s; (void)b; }
static void clear(const Nv2aSurface *s, const Nv2aRenderState *r, uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    (void)r; (void)flags; (void)argb; (void)zstencil;
    s_seen = *s; s_clears++;
}
static const Nv2aBackend s_backend = { clear, draw, NULL };

static void expect(const char *what, uint32_t got, uint32_t want)
{
    if (got != want) { printf("  %s is %u, not %u\n", what, got, want); s_bad++; }
}

static void region(const char *what, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    printf("%s\n", what);
    method(0x1D94, 0xF3);                       /* clear colour, depth and stencil */
    expect("clear x0", s_seen.clear_x0, x0); expect("clear y0", s_seen.clear_y0, y0);
    expect("clear x1", s_seen.clear_x1, x1); expect("clear y1", s_seen.clear_y1, y1);
}

int main(void)
{
    nv2a_backend_register(&s_backend);
    method(0x0208, 0x0128);                     /* A8R8G8B8, Z24S8, pitch layout */
    method(0x020C, 640 * 4);                    /* pitch */
    method(0x0210, 0x8000);                     /* colour offset */
    method(0x0214, 0xC000);                     /* depth offset */
    method(0x0200, 639u << 16 | 1);             /* clip x 1, 639 wide */
    method(0x0204, 340u << 16 | 70);            /* clip y 70, 340 high */

    region("no clear rectangle sent: the clip", 1, 70, 640, 410);
    expect("clip x", s_seen.clip_x, 1); expect("clip y", s_seen.clip_y, 70);
    expect("width", s_seen.width, 639); expect("height", s_seen.height, 340);

    method(0x1D98, 639u << 16);                 /* SET_CLEAR_RECT_HORIZONTAL 0..639 */
    method(0x1D9C, 479u << 16 | 16);            /* SET_CLEAR_RECT_VERTICAL 16..479 */
    region("its own rectangle, past the clip", 0, 16, 640, 480);
    expect("clip y", s_seen.clip_y, 70); expect("height", s_seen.height, 340);

    method(0x0208, 0x2128);                     /* the same, 2x2 anti-aliased: real pixels */
    method(0x0200, 639u << 16 | 1);
    method(0x0204, 340u << 16 | 70);
    region("anti-aliased", 0, 32, 1280, 960);
    expect("clip x", s_seen.clip_x, 2); expect("clip y", s_seen.clip_y, 140);

    expect("clears", s_clears, 3);
    return s_bad != 0;
}
