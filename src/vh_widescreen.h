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
#endif
