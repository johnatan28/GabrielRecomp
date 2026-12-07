/* GabrielRecomp.exe as shipped in a release: the one program RecompLauncher
 * runs. It holds no game code -- that is built on the player's PC by the setup
 * step -- so it only hands over:
 *
 *   GabrielRecomp.exe --prepare --game=<disc> --data <data>
 *       runs runtime\python\python.exe runtime\prepare\prepare.py, no window,
 *       its output passed straight through, its exit code returned.
 *   GabrielRecomp.exe --game=<folder> --data <data>
 *       (RecompLauncher's Play) runs <data>\build\GabrielRecomp-game.exe with
 *       the video options of <data>\settings.ini, no window of its own.
 *   GabrielRecomp.exe            (double-click, or Easy Setup skipped)
 *   GabrielRecomp.exe --options [--game=... --data ...]
 *       shows the options window first; Play there starts the game. Without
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
#include "vh_settings.h"

#define STUB_GAME_EXE L"GabrielRecomp-game.exe"

/* Appends one argument to cmd with the quoting CommandLineToArgvW undoes:
 * backslashes are literal except before a quote, where each one doubles. */
static int append_arg(wchar_t *cmd, size_t n, const wchar_t *arg)
{
    size_t len = wcslen(cmd);
    const wchar_t *p;

    if (len && len + 1 < n)
        cmd[len++] = L' ';
    if (len + 1 >= n)
        return -1;
    cmd[len++] = L'"';
    for (p = arg;; p++) {
        size_t bs = 0;
        while (*p == L'\\') {
            p++;
            bs++;
        }
        if (*p == 0) {
            bs *= 2;                       /* before the closing quote */
        } else if (*p == L'"') {
            bs = bs * 2 + 1;               /* before an escaped quote */
        }
        if (len + bs + 2 >= n)
            return -1;
        while (bs--)
            cmd[len++] = L'\\';
        if (*p == 0)
            break;
        cmd[len++] = *p;
    }
    cmd[len++] = L'"';
    cmd[len] = 0;
    return 0;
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
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    DWORD code = (DWORD)-1;

    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (job) {
        memset(&lim, 0, sizeof lim);
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    }
    if (!CreateProcessW(app, cmd, NULL, NULL, TRUE,
                        CREATE_SUSPENDED | (quiet ? CREATE_NO_WINDOW : 0),
                        NULL, NULL, &si, &pi)) {
        if (job)
            CloseHandle(job);
        return -1;
    }
    if (job)
        AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (job)
        CloseHandle(job);
    return (int)code;
}

static int env_is(const wchar_t *name, const wchar_t *value)
{
    wchar_t v[64];
    DWORD n = GetEnvironmentVariableW(name, v, 64);
    return n > 0 && n < 64 && _wcsicmp(v, value) == 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR line, int show)
{
    static wchar_t self[MAX_PATH * 2], dir[MAX_PATH * 2], app[MAX_PATH * 2], script[MAX_PATH * 2];
    static wchar_t runtime[MAX_PATH * 2], cmd[8192], opt[MAX_PATH * 2 + 16];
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
        _snwprintf_s(runtime, MAX_PATH * 2, _TRUNCATE, L"%s\\runtime", dir);
        _snwprintf_s(app, MAX_PATH * 2, _TRUNCATE, L"%s\\python\\python.exe", runtime);
        _snwprintf_s(script, MAX_PATH * 2, _TRUNCATE, L"%s\\prepare\\prepare.py", runtime);
        cmd[0] = 0;
        if (append_arg(cmd, 8192, app) || append_arg(cmd, 8192, L"-X") || append_arg(cmd, 8192, L"utf8")
            || append_arg(cmd, 8192, script)) {
            say("Command line too long.");
            return 1;
        }
        _snwprintf_s(opt, MAX_PATH * 2 + 16, _TRUNCATE, L"--game=%s", a.game);
        if (append_arg(cmd, 8192, opt) || append_arg(cmd, 8192, L"--data") || append_arg(cmd, 8192, a.data)
            || append_arg(cmd, 8192, L"--runtime") || append_arg(cmd, 8192, runtime)) {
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
    built = GetFileAttributesW(app) != INVALID_FILE_ATTRIBUTES;

    if (options || !a.has_game) {
        if (!vh_options_window(ini, data, built))
            return 0;
    } else if (!built) {
        say("The game has not been built on this PC yet. Run its setup in RecompLauncher.");
        return 3;
    }

    vh_settings_load(ini, &s);
    if (env_is(L"RECOMPLAUNCHER_MODE", L"bigpicture"))
        s.fullscreen = 1;                     /* the couch: start full screen */
    vh_settings_apply_env(&s);

    cmd[0] = 0;
    _snwprintf_s(opt, MAX_PATH * 2 + 16, _TRUNCATE, L"--game=%s", game);
    if (append_arg(cmd, 8192, app) || append_arg(cmd, 8192, opt) || append_arg(cmd, 8192, L"--data")
        || append_arg(cmd, 8192, data))
        return 1;
    LocalFree(argv);
    rc = run_child(app, cmd, 0);
    return rc == -1 ? 1 : rc;
}
