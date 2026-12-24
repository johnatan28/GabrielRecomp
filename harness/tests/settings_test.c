/* Unit test for src/stub/vh_settings.c. Run by test_settings.py:
 *   settings_test.exe <empty fixture folder>
 * Prints OK and exits 0 when every check passes. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "stub/vh_settings.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void write_text(const wchar_t *path, const char *s)
{
    FILE *f = _wfopen(path, L"wb");
    fputs(s, f);
    fclose(f);
}

static int env_is(const char *name, const char *want)
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA(name, buf, sizeof buf);
    if (!want) return n == 0;
    return n > 0 && n < sizeof buf && strcmp(buf, want) == 0;
}

int wmain(int argc, wchar_t **argv)
{
    wchar_t ini[600];
    VhSettings s, t;

    if (argc < 2) return 2;
    _snwprintf_s(ini, 600, _TRUNCATE, L"%s\\settings.ini", argv[1]);

    /* Defaults are the original behaviour. */
    vh_settings_defaults(&s);
    CHECK(s.scale == 1 && s.aspect == VH_ASPECT_FIT && s.vsync == 0 && s.fullscreen == 0);

    /* No file: defaults, and "not there" reported. */
    memset(&t, 0x55, sizeof t);
    CHECK(vh_settings_load(ini, &t) == 0);
    CHECK(memcmp(&s, &t, sizeof s) == 0);

    /* Round trip. */
    s.scale = 3; s.aspect = VH_ASPECT_BLUR; s.vsync = 1; s.fullscreen = 1;
    CHECK(vh_settings_save(ini, &s) == 0);
    CHECK(vh_settings_load(ini, &t) == 1);
    CHECK(t.scale == 3 && t.aspect == VH_ASPECT_BLUR && t.vsync == 1 && t.fullscreen == 1);

    /* The file is for people too: every key is explained. */
    {
        char buf[4096] = {0};
        FILE *f = _wfopen(ini, L"rb");
        fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        CHECK(strstr(buf, "[video]") && strstr(buf, "; ") && strstr(buf, "scale = 3")
              && strstr(buf, "aspect = blur") && strstr(buf, "vsync = 1") && strstr(buf, "fullscreen = 1"));
    }

    /* Hand-edited junk falls back to the default of that key only. */
    write_text(ini, "[video]\r\nscale = 99\r\naspect = \"wide\"\r\nvsync = yes\r\nfullscreen = 1\r\n");
    CHECK(vh_settings_load(ini, &t) == 1);
    CHECK(t.scale == 1 && t.aspect == VH_ASPECT_FIT && t.vsync == 0 && t.fullscreen == 1);
    write_text(ini, "[video]\r\nscale = -2\r\naspect = ZOOM\r\n");
    CHECK(vh_settings_load(ini, &t) == 1);
    CHECK(t.scale == 1 && t.aspect == VH_ASPECT_ZOOM);
    write_text(ini, "[video]\r\nscale = 4\r\naspect = stretch\r\n");
    CHECK(vh_settings_load(ini, &t) == 1 && t.scale == 4 && t.aspect == VH_ASPECT_STRETCH);
    write_text(ini, "[video]\r\nscale = 7\r\n");
    CHECK(vh_settings_load(ini, &t) == 1 && t.scale == 1);

    write_text(ini, "[video]\r\naspect = native\r\n");
    CHECK(vh_settings_load(ini, &t) == 1 && t.aspect == VH_ASPECT_NATIVE);
    SetEnvironmentVariableA("VH_ASPECT", NULL);
    vh_settings_apply_env(&t);
    CHECK(env_is("VH_ASPECT", "native"));

    /* Environment: what the game reads; a variable already set wins. */
    SetEnvironmentVariableA("VH_SCALE", NULL);
    SetEnvironmentVariableA("VH_ASPECT", "zoom");
    SetEnvironmentVariableA("VH_VSYNC", NULL);
    SetEnvironmentVariableA("RECOMP_FULLSCREEN", NULL);
    s.scale = 2; s.aspect = VH_ASPECT_BLUR; s.vsync = 1; s.fullscreen = 0;
    vh_settings_apply_env(&s);
    CHECK(env_is("VH_SCALE", "2"));
    CHECK(env_is("VH_ASPECT", "zoom"));
    CHECK(env_is("VH_VSYNC", "1"));
    CHECK(env_is("RECOMP_FULLSCREEN", NULL));   /* windowed = leave it unset */

    /* Defaults add nothing: a run with no settings file is the original run. */
    SetEnvironmentVariableA("VH_SCALE", NULL);
    SetEnvironmentVariableA("VH_ASPECT", NULL);
    SetEnvironmentVariableA("VH_VSYNC", NULL);
    vh_settings_defaults(&s);
    vh_settings_apply_env(&s);
    CHECK(env_is("VH_SCALE", NULL) && env_is("VH_ASPECT", NULL) && env_is("VH_VSYNC", NULL)
          && env_is("RECOMP_FULLSCREEN", NULL));

    /* Labels exist for every choice the window offers. */
    CHECK(vh_settings_scale_count() >= 4);
    CHECK(vh_settings_scale_value(0) == 1);
    CHECK(wcslen(vh_settings_aspect_label(VH_ASPECT_FIT)) > 0);

    if (fails) return 1;
    printf("OK\n");
    return 0;
}
