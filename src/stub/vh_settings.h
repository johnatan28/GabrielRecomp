/* Options of the release program (GabrielRecomp.exe), kept in
 * <data>\settings.ini so a person can read and edit them.
 *
 *   [video]
 *   scale = 1          ; 1 = original 640x480 ... 4 = 2560x1920
 *   aspect = fit       ; fit (original black bars), blur, zoom, stretch, native
 *   vsync = 0
 *   fullscreen = 0
 *
 * The game itself reads environment variables (VH_SCALE, VH_ASPECT, VH_VSYNC,
 * RECOMP_FULLSCREEN); vh_settings_apply_env turns the file into them for the
 * game's process. The defaults are the original behaviour and add nothing. */
#ifndef VH_SETTINGS_H
#define VH_SETTINGS_H

#include <wchar.h>

enum { VH_ASPECT_FIT, VH_ASPECT_BLUR, VH_ASPECT_ZOOM, VH_ASPECT_STRETCH, VH_ASPECT_NATIVE, VH_ASPECT_COUNT };
enum { VH_LANGUAGE_DEFAULT, VH_LANGUAGE_SPANISH, VH_LANGUAGE_COUNT };

typedef struct {
    int scale;        /* 1..4: whole multiples of 640x480 */
    int aspect;       /* VH_ASPECT_* */
    int vsync;        /* 0/1 */
    int fullscreen;   /* 0/1: borderless fullscreen at start (F11 toggles in game) */
    int language;     /* VH_LANGUAGE_* */
    int ambience;     /* launcher ambience only, off by default */
    int effects;      /* launcher UI cues only, off by default */
} VhSettings;

void vh_settings_defaults(VhSettings *s);

/* 1 when the file was there, 0 when not (s holds the defaults). A key that is
 * missing or not one of its values keeps its default. */
int vh_settings_load(const wchar_t *ini, VhSettings *s);

/* Writes the whole file (with comments) through a temporary file: 0 or -1. */
int vh_settings_save(const wchar_t *ini, const VhSettings *s);

/* Sets the game's variables for values that differ from the original; a
 * variable already in the environment is left alone. */
void vh_settings_apply_env(const VhSettings *s);

/* Choices the options window lists. */
int vh_settings_scale_count(void);
int vh_settings_scale_value(int i);
const wchar_t *vh_settings_scale_label(int i);
const wchar_t *vh_settings_aspect_label(int aspect);

#endif
