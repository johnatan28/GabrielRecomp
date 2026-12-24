#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vh_settings.h"

static const char *const aspect_key[VH_ASPECT_COUNT] = { "fit", "blur", "zoom", "stretch", "native" };
static const wchar_t *const aspect_label[VH_ASPECT_COUNT] = {
    L"Black bars (original)",
    L"Blurred sides",
    L"Zoom to fill (crops top and bottom)",
    L"Stretch",
    L"Native 16:9 (experimental)",
};
static const int scale_value[] = { 1, 2, 3, 4 };
static const wchar_t *const scale_label[] = {
    L"Original (640 x 480)",
    L"2x (1280 x 960)",
    L"3x (1920 x 1440)",
    L"4x (2560 x 1920)",
};
#define SCALE_COUNT ((int)(sizeof scale_value / sizeof scale_value[0]))

void vh_settings_defaults(VhSettings *s)
{
    s->scale = 1;
    s->aspect = VH_ASPECT_FIT;
    s->vsync = 0;
    s->fullscreen = 0;
    s->language = VH_LANGUAGE_DEFAULT;
    s->ambience = 0;
    s->effects = 0;
}

/* Reads one value as ASCII, trimmed of blanks and quotes. */
static void read_key(const wchar_t *ini, const wchar_t *section, const wchar_t *key, char *out, size_t n)
{
    wchar_t w[64];
    size_t i, j = 0;

    if (GetPrivateProfileStringW(section, key, L"", w, 64, ini) >= 63) {
        out[0] = 0;
        return;
    }
    for (i = 0; w[i]; i++) {
        wchar_t c = w[i];
        if (c == L' ' || c == L'\t' || c == L'"' || c == L'\'')
            continue;
        if (c > 127 || j + 1 >= n) {
            out[0] = 0;   /* not one of ours */
            return;
        }
        out[j++] = (char)c;
    }
    out[j] = 0;
}

/* A whole number in [lo, hi] written as digits only, else def. */
static int read_int(const wchar_t *ini, const wchar_t *section, const wchar_t *key, int lo, int hi, int def)
{
    char v[32], *end;
    long n;

    read_key(ini, section, key, v, sizeof v);
    if (!v[0])
        return def;
    n = strtol(v, &end, 10);
    return (*end || n < lo || n > hi) ? def : (int)n;
}

int vh_settings_load(const wchar_t *ini, VhSettings *s)
{
    char v[32];
    int i;

    vh_settings_defaults(s);
    if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES)
        return 0;
    s->scale = read_int(ini, L"video", L"scale", 1, scale_value[SCALE_COUNT - 1], 1);
    read_key(ini, L"video", L"aspect", v, sizeof v);
    for (i = 0; i < VH_ASPECT_COUNT; i++)
        if (!_stricmp(v, aspect_key[i]))
            s->aspect = i;
    s->vsync = read_int(ini, L"video", L"vsync", 0, 1, 0);
    s->fullscreen = read_int(ini, L"video", L"fullscreen", 0, 1, 0);
    s->ambience = read_int(ini, L"launcher", L"ambience", 0, 1, 0);
    s->effects = read_int(ini, L"launcher", L"effects", 0, 1, 0);
    {
        wchar_t language[16];
        GetPrivateProfileStringW(L"game", L"language", L"", language, 16, ini);
        if (wcscmp(language, L"es") == 0)
            s->language = VH_LANGUAGE_SPANISH;
    }
    return 1;
}

int vh_settings_save(const wchar_t *ini, const VhSettings *s)
{
    wchar_t tmp[MAX_PATH * 2];
    char text[1024];
    FILE *f;
    int n, ok;

    n = snprintf(text, sizeof text,
        "; GabrielRecomp options. GabrielRecomp.exe writes this file;\r\n"
        "; you can edit it by hand. A value it does not know falls back to the original.\r\n"
        "\r\n"
        "[video]\r\n"
        "; What the game draws at, in whole multiples of the console's 640 x 480:\r\n"
        "; 1 (original), 2 = 1280 x 960, 3 = 1920 x 1440, 4 = 2560 x 1920.\r\n"
        "scale = %d\r\n"
        "\r\n"
        "; The game is 4:3. On a wide screen: fit (original black bars), blur (blurred\r\n"
        "; copy of the picture at the sides), zoom (fills, crops top and bottom),\r\n"
        "; stretch (fills, wider picture), native (experimental: a wider view).\r\n"
        "aspect = %s\r\n"
        "\r\n"
        "; 1 waits for the monitor's refresh (no tearing). 0 is the original.\r\n"
        "vsync = %d\r\n"
        "\r\n"
        "; 1 starts in borderless fullscreen. F11 or Alt+Enter switches in game.\r\n"
        "fullscreen = %d\r\n"
        "\r\n[game]\r\n"
        "; default = original; es = Spanish (Europe/Australia disc).\r\n"
        "language = %s\r\n"
        "\r\n[launcher]\r\n"
        "; 0 = off; 1 = on. These sounds never change in-game audio.\r\n"
        "ambience = %d\r\n"
        "effects = %d\r\n",
        s->scale, aspect_key[(unsigned)s->aspect < VH_ASPECT_COUNT ? s->aspect : 0],
        s->vsync ? 1 : 0, s->fullscreen ? 1 : 0,
        s->language == VH_LANGUAGE_SPANISH ? "es" : "default", s->ambience ? 1 : 0, s->effects ? 1 : 0);
    if (n <= 0 || n >= (int)sizeof text)
        return -1;
    if (_snwprintf_s(tmp, MAX_PATH * 2, _TRUNCATE, L"%s.tmp", ini) < 0)
        return -1;
    f = _wfopen(tmp, L"wb");
    if (!f)
        return -1;
    ok = fwrite(text, 1, (size_t)n, f) == (size_t)n;
    ok = (fclose(f) == 0) && ok;
    if (!ok || !MoveFileExW(tmp, ini, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp);
        return -1;
    }
    return 0;
}

static void set_default_env(const char *name, const char *value)
{
    if (GetEnvironmentVariableA(name, NULL, 0) == 0)
        SetEnvironmentVariableA(name, value);
}

void vh_settings_apply_env(const VhSettings *s)
{
    char num[16];

    if (s->scale > 1) {
        snprintf(num, sizeof num, "%d", s->scale);
        set_default_env("VH_SCALE", num);
    }
    if (s->aspect > VH_ASPECT_FIT && s->aspect < VH_ASPECT_COUNT)
        set_default_env("VH_ASPECT", aspect_key[s->aspect]);
    if (s->vsync)
        set_default_env("VH_VSYNC", "1");
    if (s->fullscreen)
        set_default_env("RECOMP_FULLSCREEN", "1");
    if (s->language == VH_LANGUAGE_SPANISH)
        set_default_env("VH_GAME_LANGUAGE", "es");
}

int vh_settings_scale_count(void) { return SCALE_COUNT; }
int vh_settings_scale_value(int i) { return (i >= 0 && i < SCALE_COUNT) ? scale_value[i] : 1; }
const wchar_t *vh_settings_scale_label(int i) { return (i >= 0 && i < SCALE_COUNT) ? scale_label[i] : L""; }
const wchar_t *vh_settings_aspect_label(int a) { return ((unsigned)a < VH_ASPECT_COUNT) ? aspect_label[a] : L""; }
