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
    for (i = 1; i < argc; ++i) test_disc(argv[i]);
    return 0;
}
