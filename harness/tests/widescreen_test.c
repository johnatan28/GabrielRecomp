#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "vh_widescreen.h"

static unsigned char guest[0x240000];

static void test_guest_state(void)
{
    const VhWideLayout synthetic = { 0, 0, 0x10, 0x40, 0x80 };
    unsigned char *p = guest + synthetic.projection;
    assert(!vh_wide_apply(guest, 0x83, &synthetic));
    assert(guest[0x10] == 0);
    vh_wide_word(p, 0x3faaaaaau);
    vh_wide_word(p + 4, 0x44200000u);
    vh_wide_word(p + 8, 0x43f00000u);
    assert(!vh_wide_active(guest, &synthetic));
    assert(vh_wide_apply(guest, sizeof guest, &synthetic));
    assert(vh_wide_active(guest, &synthetic));
    assert(vh_wide_load(p) == 0x3fe38e39u);
    assert(vh_wide_load(p + 4) == 0x443aaaabu);
    assert(vh_wide_load(p + 8) == 0x43f00000u);
    assert(vh_wide_load(guest + 0x80) == 0xc2d55554u);
    guest[0x10] = 0;
    assert(!vh_wide_active(guest, &synthetic));
    assert(!vh_wide_apply(guest, sizeof guest, &synthetic));
    assert(!vh_wide_identify(guest, sizeof guest));
}

static void test_destination(void)
{
    float w, h;
    vh_wide_fit(1920, 1080, 0, 0, &w, &h);
    assert(w == 1440 && h == 1080);
    vh_wide_fit(1920, 1080, 1, 0, &w, &h);
    assert(w == 1920 && h == 1080);
    vh_wide_fit(2560, 1080, 1, 0, &w, &h);
    assert(w == 1920 && h == 1080);
    vh_wide_fit(1024, 768, 1, 0, &w, &h);
    assert(w == 1024 && h == 576);
}

#define CLOSE(a, b) ((a) - (b) < 0.01f && (b) - (a) < 0.01f)

/* Quads as the title draws them in native 16:9 (x0, x1, y0, y1 in surface pixels). */
static void test_quads(void)
{
    const float filter[4] = { 80.5f, 560.5f, 0.5f, 480.5f }, whole[4] = { 0.5f, 640.5f, 0.5f, 480.5f };
    const float band[4] = { -69.5f, 710.5f, 385.5f, 535.5f };
    const float grey[4] = { 960.0f, 0.0f, 0.0f, 160.0f }, movie[4] = { 1280.0f, 0.0f, 0.0f, 0.0f };
    const float w[4] = { 0.0f, 0.0f, 0.0f, 2.0f };
    float out[4], nan_quad[4] = { 80.5f, 560.5f, 0.5f, 480.5f };
    const float widen = vh_wide_quad_scale(filter, 640, 480, 1, 0), narrow = vh_wide_quad_scale(whole, 640, 480, 0, 1);

    assert(CLOSE(widen, 4.0f / 3.0f));
    assert(CLOSE(narrow, 0.75f));
    assert(vh_wide_quad_scale(filter, 640, 480, 0, 0) == 1);    /* a 4:3 picture that is not the scene */
    assert(vh_wide_quad_scale(filter, 640, 480, 0, 1) == 1);    /* a movie that is already 4:3 */
    assert(vh_wide_quad_scale(whole, 640, 480, 1, 0) == 1);     /* an effect that already covers the screen */
    assert(vh_wide_quad_scale(band, 640, 480, 1, 1) == 1);
    vh_wide_word((uint8_t *)&nan_quad[1], 0x7fc00000u);
    assert(vh_wide_quad_scale(nan_quad, 640, 480, 1, 1) == 1);

    /* x = row0 . (p, 0, 0, 1) / 2 + 0.5 for p = 0 and p = 1. */
    vh_wide_scale_x(out, grey, w, widen, 320.5f, 0.5f);
    assert(CLOSE(out[3] / 2 + 0.5f, 0.5f) && CLOSE((out[0] + out[3]) / 2 + 0.5f, 640.5f));
    vh_wide_scale_x(out, movie, w, narrow, 320.5f, 0.5f);
    assert(CLOSE(out[3] / 2 + 0.5f, 80.5f) && CLOSE((out[0] + out[3]) / 2 + 0.5f, 560.5f));
}

/* Optional flat guest image made offline from a local disc. No game is run. */
static void test_disc(const char *path)
{
    FILE *f = fopen(path, "rb");
    const VhWideLayout *layout;
    assert(f);
    assert(fread(guest, 1, sizeof guest, f) == sizeof guest);
    assert(fclose(f) == 0);
    layout = vh_wide_identify(guest, sizeof guest);
    assert(layout);
    assert(vh_wide_apply(guest, sizeof guest, layout));
    assert(vh_wide_active(guest, layout));
    guest[layout->function] ^= 1u;
    assert(!vh_wide_identify(guest, sizeof guest));
}

int main(int argc, char **argv)
{
    int i;
    test_guest_state();
    test_destination();
    test_quads();
    for (i = 1; i < argc; ++i) test_disc(argv[i]);
    return 0;
}
