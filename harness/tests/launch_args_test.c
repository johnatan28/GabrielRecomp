/* Unit test for src/vh_launch.c (RecompLauncher command line + data folder).
 * Built and run by test_launch_args.py; never starts the game. argv[1] is a
 * disposable fixture directory owned by the Python test. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "vh_launch.h"

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static int parse(int argc, const wchar_t **argv, VhArgs *a)
{
    char err[256] = "";
    int r = vh_parse_args(argc, (wchar_t **)argv, a, err, sizeof err);
    if (r != 0 && !err[0]) { printf("FAIL error without message\n"); g_fail++; }
    return r;
}

static int is_dir(const wchar_t *p)
{
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int wmain(int argc, wchar_t **argv)
{
    VhArgs a;
    char err[256];
    wchar_t want[MAX_PATH], buf[600];

    /* No arguments: the original behaviour (no launcher mode). */
    { const wchar_t *v[] = { L"x.exe" };
      CHECK(parse(1, v, &a) == 0); CHECK(!a.has_game && !a.has_data && !a.prepare); }

    /* The manifest's start line: --game=<folder> --data <folder>, slashes normalised. */
    { const wchar_t *v[] = { L"x.exe", L"--game=C:/D/game/", L"--data", L"C:/D" };
      CHECK(parse(4, v, &a) == 0); CHECK(a.has_game && a.has_data && !a.prepare);
      CHECK(wcscmp(a.game, L"C:\\D\\game") == 0); CHECK(wcscmp(a.data, L"C:\\D") == 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data=\\\\srv\\share\\d", L"--game", L"D:\\g" };
      CHECK(parse(4, v, &a) == 0); CHECK(wcscmp(a.data, L"\\\\srv\\share\\d") == 0); }

    /* Fail closed: relative, drive-relative, empty, missing value, repeated, unknown. */
    { const wchar_t *v[] = { L"x.exe", L"--data", L"saves" };          CHECK(parse(3, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data=C:saves" };            CHECK(parse(2, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data=\\saves" };            CHECK(parse(2, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data=" };                   CHECK(parse(2, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data" };                    CHECK(parse(2, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--data=C:\\a", L"--data=C:\\b" }; CHECK(parse(3, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--frobnicate" };              CHECK(parse(2, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--game=C:\\g" };              CHECK(parse(2, v, &a) != 0); } /* game without data */
    { const wchar_t *v[] = { L"x.exe", L"--data=C:\\a\\..\\b", L"--game=C:\\g" }; CHECK(parse(3, v, &a) != 0); }
    /* Too long for the toolkit's save-path budget once suffixes are added. */
    { wchar_t lng[400]; const wchar_t *v[] = { L"x.exe", L"--game=C:\\g", lng };
      wcscpy(lng, L"--data=C:\\"); while (wcslen(lng) < 230) wcscat(lng, L"a");
      CHECK(parse(3, v, &a) != 0); }
    /* --prepare is recognised; the setup step runs for it. */
    { const wchar_t *v[] = { L"x.exe", L"--prepare", L"--game=C:\\iso.iso", L"--data", L"C:\\D" };
      CHECK(parse(5, v, &a) == 0); CHECK(a.prepare); }
    /* RecompLauncher leaves --game out with keeps_copy once the player's copy is gone: the
     * setup step then runs from <data>\game. --data alone and --prepare alone stay refused. */
    { const wchar_t *v[] = { L"x.exe", L"--prepare", L"--data", L"C:\\D" };
      CHECK(parse(4, v, &a) == 0); CHECK(a.prepare && a.has_data && !a.has_game); }
    { const wchar_t *v[] = { L"x.exe", L"--data", L"C:\\D" };             CHECK(parse(3, v, &a) != 0); }
    { const wchar_t *v[] = { L"x.exe", L"--prepare" };                    CHECK(parse(2, v, &a) != 0); }

    /* Partition root from the environment: unset is fine, anything set must be absolute. */
    _putenv_s("RECOMP_PARTITION_ROOT", "");   /* removes it */
    CHECK(vh_check_partition_root_env(err, sizeof err) == 0);
    _putenv_s("RECOMP_PARTITION_ROOT", "relative\\parts");
    CHECK(vh_check_partition_root_env(err, sizeof err) != 0);
    _putenv_s("RECOMP_PARTITION_ROOT", "C:\\abs\\parts");
    CHECK(vh_check_partition_root_env(err, sizeof err) == 0);
    _putenv_s("RECOMP_PARTITION_ROOT", "");

    /* Data folder layout + the environment the toolkit reads, inside the fixture. */
    if (argc < 2) { printf("FAIL need fixture dir\n"); return 2; }
    _snwprintf(buf, 600, L"%s\\data dir \u00e7", argv[1]);   /* space + non-ASCII */
    { const wchar_t *v[] = { L"x.exe", L"--game=C:\\g", L"--data", buf };
      CHECK(parse(4, v, &a) == 0); }
    CHECK(vh_setup_data_dir(&a, err, sizeof err) == 0);
    _snwprintf(want, MAX_PATH, L"%s\\saves", a.data);            CHECK(is_dir(want));
    _snwprintf(want, MAX_PATH, L"%s\\saves\\partitions", a.data); CHECK(is_dir(want));
    _snwprintf(want, MAX_PATH, L"%s\\logs", a.data);             CHECK(is_dir(want));
    {   /* Env values are UTF-8 (kernel_path.c decodes them with CP_UTF8). */
        const char *s = getenv("RECOMP_SAVE_DIR"), *p = getenv("RECOMP_PARTITION_ROOT");
        wchar_t ws[MAX_PATH] = L"", wp[MAX_PATH] = L"";
        CHECK(s && p);
        if (s) MultiByteToWideChar(CP_UTF8, 0, s, -1, ws, MAX_PATH);
        if (p) MultiByteToWideChar(CP_UTF8, 0, p, -1, wp, MAX_PATH);
        _snwprintf(want, MAX_PATH, L"%s\\saves", a.data);             CHECK(wcscmp(ws, want) == 0);
        _snwprintf(want, MAX_PATH, L"%s\\saves\\partitions", a.data); CHECK(wcscmp(wp, want) == 0);
    }
    /* Logs are the working directory, so cwd-relative writes stay in {data}. */
    GetCurrentDirectoryW(MAX_PATH, buf);
    _snwprintf(want, MAX_PATH, L"%s\\logs", a.data); CHECK(_wcsicmp(buf, want) == 0);

    printf(g_fail ? "FAILED %d\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
