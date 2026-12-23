/* The D3D11 back end against a small guest memory, on WARP, without the game: a colour surface is its address, pitch and
 * format, and SET_SURFACE_CLIP is only a window onto it. Van Helsing narrows the clip to 639x340 for one quad (last frame
 * blended over this one, in cutscenes) and widens it again; a back end that takes the clip for the surface's size throws
 * the finished frame away and shows an old one.
 * argv[1]: internal scale. VH_PRESENT=toolkit makes present_sync put the frame in guest memory. */
#include "d3d11_backend.c"

#define SCREEN  0x00100000u
#define SHADOW  0x00400000u
#define ZETA    0x00500000u
#define RED     0xFFFF0000u
#define GREEN   0xFF00FF00u
#define BLUE    0xFF0000FFu
#define GREY    0xFF808080u

ptrdiff_t g_xbox_mem_offset;
static uint8_t *s_guest;
static const Nv2aBackend *s_be;
static void (*s_present)(void);
static int s_bad;

ptrdiff_t xbox_GetMemoryOffset(void) { return g_xbox_mem_offset; }
void nv2a_backend_register_with_present_sync(const Nv2aBackend *b, void (*present)(void)) { s_be = b; s_present = present; }
void nv2a_backend_enable_ffp(int on) { (void)on; }
void nv2a_backend_enable_vsh(int (*prepare)(uint64_t, uint32_t, const char *)) { (void)prepare; }
int nv2a_backend_decode_texture(const Nv2aTexture *t, uint32_t *out) { (void)t; (void)out; return 0; }
int vh_native_widescreen_active(void) { return 0; }
HWND xbox_FramebufferWindowHwnd(void) { return NULL; }
void xbox_FramebufferWindowSetExternal(int on) { (void)on; }
int xbox_FramebufferWindowExternalReady(void) { return 0; }

static Nv2aSurface surface(uint32_t va, uint32_t pitch, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    Nv2aSurface s;
    memset(&s, 0, sizeof s);
    s.color_va = va; s.pitch = pitch; s.bytes_per_pixel = 4; s.aa_sx = s.aa_sy = 1;
    s.clip_x = x; s.clip_y = y; s.width = w; s.height = h;
    return s;
}

static Nv2aRenderState state(void)
{
    Nv2aRenderState r;
    memset(&r, 0, sizeof r);
    r.color_mask = 0x01010101u; r.depth_max = 16777215.0f; r.zeta_va = ZETA;
    return r;
}

static void quad(Nv2aSurface s, float x0, float y0, float x1, float y1, uint32_t argb)
{
    const float x[6] = { x0, x1, x0, x1, x1, x0 }, y[6] = { y0, y0, y1, y0, y1, y1 };
    Nv2aRenderState r = state();
    Nv2aVertex v[6];
    Nv2aBatch b;
    int i;
    memset(v, 0, sizeof v);
    memset(&b, 0, sizeof b);
    for (i = 0; i < 6; i++) { v[i].x = x[i]; v[i].y = y[i]; v[i].rhw = 1.0f; v[i].diffuse = argb; }
    b.vertices = v; b.count = 6; b.state = &r;
    s_be->draw(&s, &b);
}

static void clear(Nv2aSurface s, uint32_t argb)
{
    Nv2aRenderState r = state();
    if (!s.clear_x1) {
        s.clear_x0 = s.clip_x; s.clear_x1 = s.clip_x + s.width;
        s.clear_y0 = s.clip_y; s.clear_y1 = s.clip_y + s.height;
    }
    s_be->clear(&s, &r, 0xF3u, argb, 0xFFFFFF00u);
}

/* A quad through the fixed-function vertex stage, in the title's own pixels: XDK D3D adds 0.53125 to every position. */
static void quad_ffp(Nv2aSurface s, float x0, float y0, float x1, float y1, uint32_t argb)
{
    static const uint32_t index[6] = { 0, 1, 2, 1, 3, 2 };
    Nv2aRenderState r = state();
    Nv2aFfpConstants k;
    Nv2aFfpVertex v[4];
    Nv2aFfpBatch f;
    Nv2aCombiner rc;
    Nv2aBatch b;
    int i;
    memset(&k, 0, sizeof k); memset(v, 0, sizeof v); memset(&f, 0, sizeof f); memset(&rc, 0, sizeof rc); memset(&b, 0, sizeof b);
    for (i = 0; i < 4; i++) {
        k.composite[i * 5] = 1.0f;
        v[i].pos[0] = (i & 1) ? x1 : x0; v[i].pos[1] = (i & 2) ? y1 : y0; v[i].pos[3] = 1.0f; v[i].diffuse = argb;
    }
    k.vp_off[0] = k.vp_off[1] = 0.53125f;
    k.misc[0] = k.misc[1] = 1.0f;
    rc.control = 1; rc.final0 = 0x04; rc.final1 = 0x1400;               /* the diffuse colour, as it is */
    f.vertices = v; f.nvertices = 4; f.indices = index; f.nindices = 6; f.k = &k;
    b.count = 6; b.state = &r; b.combiner = &rc; b.ffp = &f;
    s_be->draw(&s, &b);
}

static void show(void) { s_present(); s_be->flip(); }

static void pixel(const char *what, uint32_t va, uint32_t pitch, uint32_t x, uint32_t y, uint32_t want)
{
    uint32_t got = *(uint32_t *)(s_guest + va + (size_t)y * pitch + x * 4u);
    if ((got ^ want) & 0x00FFFFFFu) { printf("  %s: (%u,%u) is %06X, not %06X\n", what, x, y, got & 0xFFFFFFu, want & 0xFFFFFFu); s_bad++; }
}

int main(int argc, char **argv)
{
    const uint32_t p = 640 * 4, sp = 128 * 4;
    char scale[32];
    snprintf(scale, sizeof scale, "VH_SCALE=%s", argc > 1 ? argv[1] : "1");
    _putenv(scale); _putenv("VH_GPU=warp"); _putenv("VH_PRESENT=toolkit");
    s_guest = VirtualAlloc(NULL, 0x01000000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    g_xbox_mem_offset = (ptrdiff_t)s_guest;
    gabriel_d3d11_backend_register();

    /* An older frame, so that a lost one shows something else than black. */
    quad(surface(SCREEN, p, 0, 0, 640, 480), 0, 0, 640, 480, GREY);
    show();
    pixel("older frame", SCREEN, p, 320, 240, GREY);

    /* This frame: whole surface, one pass through a narrower clip, whole surface again. */
    clear(surface(SCREEN, p, 0, 0, 640, 480), GREEN);
    quad(surface(SCREEN, p, 0, 70, 639, 340), 0, 0, 640, 480, BLUE);
    quad(surface(SCREEN, p, 0, 0, 640, 480), 600, 20, 620, 40, RED);
    show();
    pixel("above the clip", SCREEN, p, 10, 10, GREEN);
    pixel("last row above", SCREEN, p, 10, 69, GREEN);
    pixel("first row inside", SCREEN, p, 10, 70, BLUE);
    pixel("inside", SCREEN, p, 320, 240, BLUE);
    pixel("last row inside", SCREEN, p, 10, 409, BLUE);
    pixel("first row below", SCREEN, p, 10, 410, GREEN);
    pixel("last column inside", SCREEN, p, 638, 240, BLUE);
    pixel("right of the clip", SCREEN, p, 639, 240, GREEN);
    pixel("after the clip widened", SCREEN, p, 610, 30, RED);

    /* A clear covers its rectangle and leaves the rest. */
    clear(surface(SCREEN, p, 0, 0, 320, 480), GREY);
    show();
    pixel("cleared half", SCREEN, p, 319, 240, GREY);
    pixel("kept half", SCREEN, p, 320, 240, BLUE);
    pixel("kept half, corner", SCREEN, p, 610, 30, RED);

    /* Half a pixel into the surface is its edge at every scale: a full-screen quad leaves no line at the left or the top,
     * whether the title took the half pixel off or not, and a quad that starts further in still starts there. */
    clear(surface(SCREEN, p, 0, 0, 640, 480), GREY);
    quad_ffp(surface(SCREEN, p, 0, 0, 640, 480), 0, 0, 640, 480, BLUE);
    show();
    pixel("left edge", SCREEN, p, 0, 240, BLUE);
    pixel("top edge", SCREEN, p, 320, 0, BLUE);
    pixel("right edge", SCREEN, p, 639, 240, BLUE);
    pixel("bottom edge", SCREEN, p, 320, 479, BLUE);
    quad_ffp(surface(SCREEN, p, 0, 0, 640, 480), -0.5f, -0.5f, 639.5f, 479.5f, RED);
    quad_ffp(surface(SCREEN, p, 0, 0, 640, 480), 1, 1, 640, 480, GREEN);
    show();
    pixel("left edge, half pixel taken off", SCREEN, p, 0, 240, RED);
    pixel("top edge, half pixel taken off", SCREEN, p, 320, 0, RED);
    pixel("one pixel in", SCREEN, p, 2, 2, GREEN);

    /* A surface first seen through a small window keeps what was drawn there when the window grows, and takes the rest from
     * guest memory. The shadow maps: cleared whole, drawn one pixel in from the border. */
    {
        uint32_t i;
        for (i = 0; i < 128 * 128; i++) ((uint32_t *)(s_guest + SHADOW))[i] = GREY;
    }
    clear(surface(SHADOW, sp, 0, 0, 64, 64), RED);
    quad(surface(SHADOW, sp, 1, 1, 126, 126), 32, 32, 200, 200, BLUE);
    quad(surface(SHADOW, sp, 0, 0, 128, 128), 100, 0, 104, 4, GREEN);
    target_readback(target_find(SHADOW), VH_READBACK_SYNC);
    pixel("shadow map, small window", SHADOW, sp, 10, 10, RED);
    pixel("shadow map, over it", SHADOW, sp, 40, 40, BLUE);
    pixel("shadow map, last inside", SHADOW, sp, 126, 126, BLUE);
    pixel("shadow map, right border", SHADOW, sp, 127, 126, GREY);
    pixel("shadow map, bottom border", SHADOW, sp, 126, 127, GREY);
    pixel("shadow map, left border", SHADOW, sp, 0, 100, GREY);
    pixel("shadow map, whole again", SHADOW, sp, 102, 2, GREEN);

    /* A clear's rectangle can reach past the clip, and is cut to the surface. */
    {
        Nv2aSurface s = surface(SHADOW, sp, 32, 32, 16, 16);
        s.clear_x1 = 4096; s.clear_y1 = 100;
        clear(s, GREEN);
    }
    target_readback(target_find(SHADOW), VH_READBACK_SYNC);
    pixel("clear past the clip", SHADOW, sp, 127, 99, GREEN);
    pixel("below that clear", SHADOW, sp, 40, 100, BLUE);

    printf("scale %s: %d wrong\n", argc > 1 ? argv[1] : "1", s_bad);
    return s_bad != 0;
}
