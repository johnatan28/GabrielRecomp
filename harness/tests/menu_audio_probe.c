/* Silent standalone probe. From an MSVC Developer Command Prompt:
 * cl /nologo /std:c11 /W4 /WX harness/tests/menu_audio_probe.c /Fe:menu_audio_probe.exe
 * menu_audio_probe.exe
 * Tests menu cues without an audio device. test_launcher_resources.py checks the recorded loop. */
#include "../../src/stub/vh_menu_audio.h"
#define VH_MENU_AUDIO_SYNTH_ONLY
#include "../../src/stub/vh_menu_audio.c"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)


static int16_t selection[VH_SELECT_SAMPLES];
static int16_t confirm[VH_CONFIRM_SAMPLES];

static double cue_rms(const int16_t *pcm, int count)
{
    double energy = 0.0;
    int i;
    for (i = 0; i < count; ++i) {
        CHECK(abs(pcm[i]) <= 4200);
        energy += (double)pcm[i] * pcm[i];
    }
    return sqrt(energy / count);
}

static void test_distinct_bounded_cues(void)
{
    int i;
    int different = 0;

    CHECK(VH_SELECT_SAMPLES >= VH_SAMPLE_RATE * 40 / 1000);
    CHECK(VH_SELECT_SAMPLES <= VH_SAMPLE_RATE * 90 / 1000);
    CHECK(VH_CONFIRM_SAMPLES > 2 * VH_SELECT_SAMPLES);
    CHECK(VH_CONFIRM_SAMPLES <= VH_SAMPLE_RATE / 4);
    vh_synthesize_cue(selection, 0);
    vh_synthesize_cue(confirm, 1);
    CHECK(cue_rms(selection, VH_SELECT_SAMPLES) > 200.0);
    CHECK(cue_rms(confirm, VH_CONFIRM_SAMPLES) > 300.0);
    for (i = 0; i < VH_SELECT_SAMPLES; ++i) {
        if (abs(selection[i] - confirm[i]) > 300)
            ++different;
    }
    CHECK(different > VH_SELECT_SAMPLES / 3);
    CHECK(cue_rms(confirm + VH_SELECT_SAMPLES, VH_CONFIRM_SAMPLES - VH_SELECT_SAMPLES) > 250.0);
}

int main(void)
{
    test_distinct_bounded_cues();
    puts("OK: distinct, bounded selection and confirmation cues");
    return EXIT_SUCCESS;
}
