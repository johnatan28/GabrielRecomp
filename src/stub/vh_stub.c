/* GabrielRecomp.exe as shipped in a release: the one program RecompLauncher
 * runs. It holds no game code -- that is built on the player's PC by the setup
 * step -- so it only hands over:
 *
 *   GabrielRecomp.exe --prepare [--game=<disc>] --data <data>
 *       runs runtime\python\python.exe runtime\prepare\prepare.py, no window,
 *       its output passed straight through, its exit code returned. Without
 *       --game the copy the last build kept, <data>\game, is the source.
 *   GabrielRecomp.exe --game=<folder> --data <data>
 *       (RecompLauncher's Play) runs <data>\build\GabrielRecomp-game.exe with
 *       the game and video options of <data>\settings.ini, no window of its own.
 *   GabrielRecomp.exe            (double-click, or Easy Setup skipped)
 *   GabrielRecomp.exe --options [--game=... --data ...]
 *       shows the window first: when the game is not built yet it asks for the
 *       player's disc image or folder, checks it and runs the setup step with a
 *       progress bar (the same step as --prepare); then the options and Play. Without
 *       --data the data folder is RECOMPLAUNCHER_DATA, else <exe folder>\recompdata
 *       (the folder RecompLauncher uses), so both find the same build and saves.
 *
 * Both children are put in a job that dies with this process, so the
 * launcher's Cancel (which ends this program) ends the build too. */
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>
#include "vh_launch.h"
#include "vh_options_window.h"
#include "vh_proc.h"
#include "vh_settings.h"

#define STUB_GAME_EXE L"GabrielRecomp-game.exe"

/* 1: installed for this package, 0: missing, -1: needs rebuild. */
static int built_game(const wchar_t *app, const wchar_t *data, const wchar_t *dir) {
    wchar_t marker[MAX_PATH * 2], version[MAX_PATH * 2];
    char expected[128], metadata[1024], *id, *end;
    FILE *fp;
    size_t size;
    DWORD exe_attrs = GetFileAttributesW(app);
    DWORD marker_attrs;
    if (exe_attrs == INVALID_FILE_ATTRIBUTES || (exe_attrs & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    if (_snwprintf_s(marker, MAX_PATH * 2, _TRUNCATE, L"%s\\build\\prepared.json", data) < 0)
        return 0;
    marker_attrs = GetFileAttributesW(marker);
    if (marker_attrs == INVALID_FILE_ATTRIBUTES || (marker_attrs & FILE_ATTRIBUTE_DIRECTORY))
        return 0;
    if (_snwprintf_s(version, MAX_PATH * 2, _TRUNCATE, L"%s\\runtime\\build_id.txt", dir) < 0)
        return -1;
    if (GetFileAttributesW(version) == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        /* Keep the development stub runnable without a packaged SDK. */
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 1 : -1;
    }
    fp = _wfopen(version, L"rb");
    if (!fp) return -1;
    size = fread(expected, 1, sizeof expected - 1, fp);
    if (!feof(fp) || ferror(fp)) size = 0;
    fclose(fp);
    expected[size] = 0;
    expected[strcspn(expected, "\r\n")] = 0;
    if (!expected[0]) return -1;

    fp = _wfopen(marker, L"rb");
    if (!fp) return -1;
    size = fread(metadata, 1, sizeof metadata - 1, fp);
    if (!feof(fp) || ferror(fp)) size = 0;
    fclose(fp);
    metadata[size] = 0;
    /* The locally generated marker places build_id first. Accept JSON whitespace. */
    id = metadata + strspn(metadata, " \t\r\n");
    if (*id++ != '{') return -1;
    id += strspn(id, " \t\r\n");
    if (strncmp(id, "\"build_id\"", sizeof "\"build_id\"" - 1) != 0) return -1;
    id += sizeof "\"build_id\"" - 1;
    id += strspn(id, " \t\r\n");
    if (*id++ != ':') return -1;
    id += strspn(id, " \t\r\n");
    if (*id++ != '"' || !(end = strchr(id, '"'))) return -1;
    *end = 0;
    return strcmp(expected, id) == 0 ? 1 : -1;
}

static void say(const char *msg)
{
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD type = (h && h != INVALID_HANDLE_VALUE) ? GetFileType(h) : FILE_TYPE_UNKNOWN;

    if (type == FILE_TYPE_PIPE || type == FILE_TYPE_DISK || type == FILE_TYPE_CHAR) {
        DWORD w;
        WriteFile(h, msg, (DWORD)strlen(msg), &w, NULL);
        WriteFile(h, "\n", 1, &w, NULL);
    } else {
        MessageBoxA(NULL, msg, "GabrielRecomp", MB_ICONINFORMATION);
    }
}

/* Runs cmd (no window when quiet), waits, returns its exit code or -1. */
static int run_child(const wchar_t *app, wchar_t *cmd, int quiet)
{
    VhChild c;
    if (vh_child_start(&c, app, cmd, quiet, 0))
        return -1;
    return vh_child_finish(&c);
}

static int env_is(const wchar_t *name, const wchar_t *value)
{
    wchar_t v[64];
    DWORD n = GetEnvironmentVariableW(name, v, 64);
    return n > 0 && n < 64 && _wcsicmp(v, value) == 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR line, int show)
{
    static wchar_t self[MAX_PATH * 2], dir[MAX_PATH * 2], app[MAX_PATH * 2];
    static wchar_t cmd[VH_CMD_MAX], opt[MAX_PATH * 2 + 16];
    static wchar_t data[MAX_PATH * 2], game[MAX_PATH * 2], ini[MAX_PATH * 2];
    int argc = 0, rc, i, j, options = 0, built;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    VhArgs a;
    VhSettings s;
    char err[512];
    wchar_t *slash;
    DWORD n;

    (void)inst; (void)prev; (void)line; (void)show;
    if (!argv)
        return 1;
    for (i = j = 1; i < argc; i++) {          /* --options is the stub's own */
        if (wcscmp(argv[i], L"--options") == 0)
            options = 1;
        else
            argv[j++] = argv[i];
    }
    argc = j;
    memset(&a, 0, sizeof a);
    if (argc > 1 && vh_parse_args(argc, argv, &a, err, sizeof err)) {
        say(err);
        return 2;
    }
    n = GetModuleFileNameW(NULL, self, MAX_PATH * 2);
    if (n == 0 || n >= MAX_PATH * 2)
        return 1;
    wcscpy_s(dir, MAX_PATH * 2, self);
    slash = wcsrchr(dir, L'\\');
    if (!slash)
        return 1;
    *slash = 0;

    if (a.prepare) {
        if (a.has_game)
            wcscpy_s(game, MAX_PATH * 2, a.game);
        else
            _snwprintf_s(game, MAX_PATH * 2, _TRUNCATE, L"%s\\game", a.data);
        if (vh_prepare_cmd(app, cmd, VH_CMD_MAX, dir, game, a.data)) {
            say("Command line too long.");
            return 1;
        }
        rc = run_child(app, cmd, 1);
        if (rc == -1) {
            say("This release is incomplete (runtime\\python is missing). Reinstall the game.");
            return 1;
        }
        return rc;
    }

    /* Data folder: --data, else RecompLauncher's, else <exe folder>\recompdata. */
    if (a.has_data)
        wcscpy_s(data, MAX_PATH * 2, a.data);
    else {
        n = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", data, VH_LAUNCH_PATH_MAX);
        if (n == 0 || n >= VH_LAUNCH_PATH_MAX)
            _snwprintf_s(data, MAX_PATH * 2, _TRUNCATE, L"%s\\recompdata", dir);
    }
    if (a.has_game)
        wcscpy_s(game, MAX_PATH * 2, a.game);
    else
        _snwprintf_s(game, MAX_PATH * 2, _TRUNCATE, L"%s\\game", data);
    _snwprintf_s(ini, MAX_PATH * 2, _TRUNCATE, L"%s\\settings.ini", data);
    _snwprintf_s(app, MAX_PATH * 2, _TRUNCATE, L"%s\\build\\" STUB_GAME_EXE, data);
    built = built_game(app, data, dir);

    if (options || !a.has_game) {
        VhWindowArgs w;
        w.dir = dir;
        w.data = data;
        w.ini = ini;
        w.built = built > 0;
        w.needs_update = built < 0;
        if (!vh_options_window(&w, &s))
            return 0;
    } else
        vh_settings_load(ini, &s);
    built = built_game(app, data, dir);
    if (built <= 0) {
        say(built < 0 ? "The installed game needs an update. Run setup again in RecompLauncher or open GabrielRecomp with --options."
                      : "The game has not been built on this PC yet. Run its setup in RecompLauncher.");
        return 3;
    }

    if (env_is(L"RECOMPLAUNCHER_MODE", L"bigpicture"))
        s.fullscreen = 1;                     /* the couch: start full screen */
    vh_settings_apply_env(&s);

    cmd[0] = 0;
    _snwprintf_s(opt, MAX_PATH * 2 + 16, _TRUNCATE, L"--game=%s", game);
    if (vh_append_arg(cmd, VH_CMD_MAX, app) || vh_append_arg(cmd, VH_CMD_MAX, opt)
        || vh_append_arg(cmd, VH_CMD_MAX, L"--data") || vh_append_arg(cmd, VH_CMD_MAX, data))
        return 1;
    LocalFree(argv);
    rc = run_child(app, cmd, 0);
    return rc == -1 ? 1 : rc;
}
