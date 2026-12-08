#include "vh_menu_audio.h"
#include "vh_stub_resources.h"

#include <math.h>
#include <stdint.h>

enum {
    VH_SAMPLE_RATE = VH_MENU_PCM_RATE,
    VH_BED_SAMPLES = VH_FIREPLACE_SECONDS * VH_SAMPLE_RATE,
    VH_SELECT_SAMPLES = VH_SAMPLE_RATE * 60 / 1000,
    VH_CONFIRM_SAMPLES = VH_SAMPLE_RATE * 180 / 1000
};

static float vh_smoothstep(float x)
{
    return x * x * (3.0f - 2.0f * x);
}


static float vh_cue_strike(int age, int length, float pitch, float drop, float overtone)
{
    const float tau = 6.28318530718f;
    const int attack_samples = VH_SAMPLE_RATE * 4 / 1000;
    float t, phase, attack, tail;

    if (age < 0 || age >= length)
        return 0.0f;
    t = (float)age / (float)length;
    attack = age < attack_samples
        ? vh_smoothstep((float)age / (float)attack_samples) : 1.0f;
    tail = 1.0f - t;
    phase = (float)age * (tau / (float)VH_SAMPLE_RATE) * (pitch - drop * t * 0.5f);
    return attack * tail * tail
        * (0.73f * sinf(phase) + overtone * tail * sinf(phase * 2.41f));
}

static void vh_synthesize_cue(int16_t *out, int confirm)
{
    int count = confirm ? VH_CONFIRM_SAMPLES : VH_SELECT_SAMPLES;
    const int second = VH_SAMPLE_RATE * 38 / 1000;
    int i;

    for (i = 0; i < count; ++i) {
        /* Short wood-like tap vs. a two-note rising, softer metal chime. */
        float sample = confirm
            ? 2950.0f * vh_cue_strike(i, count, 392.0f, 6.0f, 0.20f)
                + 2400.0f * vh_cue_strike(i - second, count - second, 587.0f, 8.0f, 0.14f)
            : 2900.0f * vh_cue_strike(i, count, 540.0f, 220.0f, 0.27f);
        out[i] = (int16_t)sample;
    }
}

#ifndef VH_MENU_AUDIO_SYNTH_ONLY

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <string.h>

/* Two independent output handles: an effect never resets the ambience. The GUI
 * thread owns the handles; WinMM returns data without callbacks or window messages. */
typedef struct {
    HWAVEOUT handle;
    WAVEHDR headers[2];
    WAVEHDR *queued;
    int16_t *samples;
    int attempted;
    int ready;
} VhMenuOutput;

static VhMenuOutput vh_bed;
static VhMenuOutput vh_fx;
static int vh_effects_enabled;

static DWORD vh_header_flags(const volatile WAVEHDR *header)
{
    return header->dwFlags;
}

static int vh_output_busy(const VhMenuOutput *output)
{
    return output->queued && !(vh_header_flags(output->queued) & WHDR_DONE);
}

static void vh_output_forget(VhMenuOutput *output)
{
    free(output->samples);
    output->samples = NULL;
    output->handle = NULL;
    output->queued = NULL;
    output->headers[0] = (WAVEHDR){0};
    output->headers[1] = (WAVEHDR){0};
}

static void vh_output_stop(VhMenuOutput *output)
{
    MMRESULT result;
    int i;

    output->ready = 0;
    if (!output->handle)
        return;
    if (vh_output_busy(output)) {
        result = waveOutReset(output->handle);
        if (result == MMSYSERR_INVALHANDLE) {
            vh_output_forget(output);
            return;
        }
        if (result != MMSYSERR_NOERROR)
            return;
    }
    output->queued = NULL;
    for (i = 0; i < 2; ++i) {
        WAVEHDR *header = &output->headers[i];
        if (!(vh_header_flags(header) & WHDR_PREPARED))
            continue;
        result = waveOutUnprepareHeader(output->handle, header, sizeof *header);
        if (result == MMSYSERR_INVALHANDLE) {
            vh_output_forget(output);
            return;
        }
        if (result != MMSYSERR_NOERROR)
            return;
    }
    result = waveOutClose(output->handle);
    /* Do not free PCM still owned by a failing driver. A later stop can retry. */
    if (result == MMSYSERR_NOERROR || result == MMSYSERR_INVALHANDLE)
        vh_output_forget(output);
}

static int vh_output_open(VhMenuOutput *output, unsigned samples)
{
    const WAVEFORMATEX format = {
        WAVE_FORMAT_PCM, 1, VH_SAMPLE_RATE, VH_SAMPLE_RATE * 2, 2, 16, 0
    };
    HWAVEOUT handle = NULL;

    if (output->attempted)
        return 0;
    /* Do not hammer a missing device on an active menu or on every keystroke. */
    output->attempted = 1;
    if (output->handle)
        vh_output_stop(output);
    if (output->handle || waveOutOpen(&handle, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL)
            != MMSYSERR_NOERROR)
        return 0;
    output->handle = handle;
    output->samples = malloc(samples * sizeof *output->samples);
    if (!output->samples) {
        vh_output_stop(output);
        return 0;
    }
    return 1;
}

static int vh_output_prepare(VhMenuOutput *output, WAVEHDR *header, int16_t *pcm, DWORD bytes)
{
    *header = (WAVEHDR){0};
    header->lpData = (LPSTR)pcm;
    header->dwBufferLength = bytes;
    return waveOutPrepareHeader(output->handle, header, sizeof *header) == MMSYSERR_NOERROR;
}

static void vh_output_write(VhMenuOutput *output, WAVEHDR *header)
{
    if (waveOutWrite(output->handle, header, sizeof *header) == MMSYSERR_NOERROR)
        output->queued = header;
    else
        vh_output_stop(output);
}

static void vh_bed_start(void)
{
    const DWORD bytes = VH_BED_SAMPLES * sizeof(int16_t);
    WAVEHDR *loop = &vh_bed.headers[0];
    HMODULE module;
    HRSRC asset;
    HGLOBAL data;
    const void *pcm;

    if (vh_bed.attempted)
        return;
    module = GetModuleHandleW(NULL);
    asset = FindResourceW(module, MAKEINTRESOURCEW(IDR_FIREPLACE), MAKEINTRESOURCEW(10));
    data = asset && SizeofResource(module, asset) == bytes ? LoadResource(module, asset) : NULL;
    pcm = data ? LockResource(data) : NULL;
    if (!pcm) {
        vh_bed.attempted = 1;
        return;
    }
    if (!vh_output_open(&vh_bed, VH_BED_SAMPLES))
        return;
    memcpy(vh_bed.samples, pcm, bytes);
    if (!vh_output_prepare(&vh_bed, loop, vh_bed.samples, bytes)) {
        vh_output_stop(&vh_bed);
        return;
    }
    loop->dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
    loop->dwLoops = MAXDWORD;
    vh_output_write(&vh_bed, loop);
}

static void vh_effects_start(void)
{
    int16_t *confirm;
    if (!vh_output_open(&vh_fx, VH_SELECT_SAMPLES + VH_CONFIRM_SAMPLES))
        return;
    confirm = vh_fx.samples + VH_SELECT_SAMPLES;
    vh_synthesize_cue(vh_fx.samples, 0);
    vh_synthesize_cue(confirm, 1);
    if (!vh_output_prepare(&vh_fx, &vh_fx.headers[0], vh_fx.samples, VH_SELECT_SAMPLES * sizeof(int16_t))
            || !vh_output_prepare(&vh_fx, &vh_fx.headers[1], confirm, VH_CONFIRM_SAMPLES * sizeof(int16_t))) {
        vh_output_stop(&vh_fx);
        return;
    }
    vh_fx.ready = 1;
}

void vh_menu_audio_set(int ambience, int effects, int active)
{
    vh_effects_enabled = active && effects;
    if (!vh_effects_enabled) {
        vh_output_stop(&vh_fx);
        vh_fx.attempted = 0;
    }
    if (active && ambience) {
        vh_bed_start();
    } else {
        vh_output_stop(&vh_bed);
        vh_bed.attempted = 0;
    }
}

void vh_menu_audio_cue(int confirm)
{
    if (!vh_effects_enabled)
        return;
    if (!vh_fx.ready)
        vh_effects_start();
    if (!vh_fx.ready)
        return;
    if (vh_output_busy(&vh_fx)) {
        /* Do not build a backlog when navigating quickly; confirm has priority. */
        if (!confirm)
            return;
        if (waveOutReset(vh_fx.handle) != MMSYSERR_NOERROR) {
            vh_output_stop(&vh_fx);
            return;
        }
    }
    vh_fx.queued = NULL;
    vh_output_write(&vh_fx, &vh_fx.headers[confirm != 0]);
}

void vh_menu_audio_close(void)
{
    vh_menu_audio_set(0, 0, 0);
}

#endif /* VH_MENU_AUDIO_SYNTH_ONLY */
