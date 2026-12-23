#ifndef VH_WIDESCREEN_H
#define VH_WIDESCREEN_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint32_t function;
    uint64_t fingerprint;
    uint32_t flag, projection, offset;
} VhWideLayout;

static inline uint32_t vh_wide_load(const uint8_t *p)
{
    uint32_t word;
    memcpy(&word, p, sizeof word);
    return word;
}

static inline void vh_wide_word(uint8_t *p, uint32_t word)
{
    memcpy(p, &word, sizeof word);
}

static inline const VhWideLayout *vh_wide_identify(const uint8_t *mem, size_t size)
{
    /* Guest VAs (toolkit RAM starts at VA 0). Fingerprints identify the 101-byte
     * title routine, not the whole disc (setup verifies the disc separately). */
    static const VhWideLayout known[] = {
        { 0x74c00u, UINT64_C(0xd967381639896454), 0x23e804u, 0x231888u, 0x23ed34u },
        { 0x74c50u, UINT64_C(0x2c6051e565bcac91), 0x23ebc4u, 0x231c48u, 0x23f0f4u },
    };
    size_t i, j;
    for (i = 0; i < sizeof known / sizeof known[0]; ++i) {
        const VhWideLayout *p = &known[i];
        uint64_t hash = UINT64_C(0xcbf29ce484222325);
        if (size < p->function + 101u) continue;
        for (j = 0; j < 101u; ++j)
            hash = (hash ^ mem[p->function + j]) * UINT64_C(0x100000001b3);
        if (hash == p->fingerprint) return p;
    }
    return NULL;
}

static inline int vh_wide_apply(uint8_t *mem, size_t size, const VhWideLayout *p)
{
    uint8_t *proj, *offset;
    if (!p || size < 12u || p->flag >= size || p->projection > size - 12u || p->offset > size - 8u)
        return 0;
    proj = mem + p->projection;
    offset = mem + p->offset;
    if (mem[p->flag] != 0 || vh_wide_load(proj) != 0x3faaaaaau ||
        vh_wide_load(proj + 4) != 0x44200000u || vh_wide_load(proj + 8) != 0x43f00000u ||
        vh_wide_load(offset) || vh_wide_load(offset + 4))
        return 0;

    /* Native toggle's enable branch: 16:9, logical width 853 1/3, left -106 2/3. */
    vh_wide_word(proj, 0x3fe38e39u);
    vh_wide_word(proj + 4, 0x443aaaabu);
    vh_wide_word(offset, 0xc2d55554u);
    mem[p->flag] = 1;
    return 1;
}

static inline int vh_wide_active(const uint8_t *mem, const VhWideLayout *p)
{
    return p && vh_wide_load(mem + p->projection) == 0x3fe38e39u && mem[p->flag] == 1;
}

static inline void vh_wide_fit(float width, float height, int wide, int zoom, float *w, float *h)
{
    const float fw = wide ? 16.0f : 4.0f, fh = wide ? 9.0f : 3.0f;
    float sx = width / fw, sy = height / fh;
    float k = zoom ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy);
    *w = fw * k;
    *h = fh * k;
}

/* Native 16:9 and the two full-screen quads the title draws without its wide layout:
 * - the greyscale filter (main menu, pause) copies the whole scene to logical x 0..640, which the wide layout puts
 *   in the middle 4:3. That leaves a squeezed grey scene with the coloured one showing at both sides: widen by 4/3.
 * - a movie frame covers the whole surface, so its 4:3 picture is stretched: narrow by 3/4. The title clears the
 *   surface to black before every movie frame, so the sides stay black.
 * quad is x0, x1, y0, y1 in surface pixels. Returns the horizontal scale about its centre; 1 leaves it alone. */
static inline int vh_wide_near(float a, float b)
{
    return a - b <= 1.0f && b - a <= 1.0f;          /* false for NaN */
}

static inline float vh_wide_quad_scale(const float quad[4], float width, float height, int scene_copy, int movie)
{
    if (!vh_wide_near(quad[2], 0.0f) || !vh_wide_near(quad[3], height))
        return 1.0f;
    if (scene_copy && vh_wide_near(quad[0], width * 0.125f) && vh_wide_near(quad[1], width * 0.875f))
        return 4.0f / 3.0f;
    if (movie && vh_wide_near(quad[0], 0.0f) && vh_wide_near(quad[1], width))
        return 0.75f;
    return 1.0f;
}

/* Row 0 (x) of a matrix whose result is divided by row 3 (w) and then moved by `offset`, scaled about `centre`:
 * x' = centre + scale * (x - centre). */
static inline void vh_wide_scale_x(float out[4], const float row0[4], const float row3[4], float scale, float centre,
                                   float offset)
{
    int i;
    for (i = 0; i < 4; ++i)
        out[i] = scale * row0[i] + (1.0f - scale) * (centre - offset) * row3[i];
}
#endif
