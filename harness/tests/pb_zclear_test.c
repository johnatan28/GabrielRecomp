/* The software depth buffer belongs to the software rasteriser. With a back end
 * drawing nothing reads it, and clearing its 5 MB at every depth clear (three a
 * frame in Van Helsing) cost the GPU thread about 1 ms a frame.
 * Built with malloc=test_malloc: the buffer is allocated on its first use. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nv2a_backend.h"

static uint32_t s_memory[0x4000];
static int s_zbuffers;

void *test_malloc(size_t n) { if (n >= 4u << 20) s_zbuffers++; return calloc(1, n); }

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
static void draw(const Nv2aSurface *s, const Nv2aBatch *b) { (void)s; (void)b; }
static const Nv2aBackend s_backend = { NULL, draw, NULL };

static int depth_clear(void)
{
    int before = s_zbuffers;
    method(0x0208, 0x0028);     /* A8R8G8B8, Z24S8 */
    method(0x0200, 1u << 16);   /* 1x1 clip */
    method(0x0204, 1u << 16);
    method(0x020C, 4);          /* pitch */
    method(0x0210, 0x8000);     /* colour offset */
    method(0x0214, 0xC000);     /* depth offset */
    method(0x1D94, 0x01);       /* clear depth */
    return s_zbuffers - before;
}

int main(void)
{
    int with, without;
    nv2a_backend_register(&s_backend);
    with = depth_clear();
    nv2a_backend_register(NULL);
    without = depth_clear();
    printf("software depth buffers touched: %d with a back end, %d without\n", with, without);
    return with != 0 || without != 1;
}
