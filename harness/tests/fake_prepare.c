/* Stands in for runtime\python\python.exe in test_stub_options.py. It is run as
 *   python.exe -X utf8 <prepare.py> [--check] --game=<disc> [--data <data>] --runtime <dir>
 * and acts like the setup step: progress lines on stdout, then
 *   - a disc path containing "wrong": "wrong-input game ..." and exit 2;
 *   - a disc path containing "fail":  exit 1 after some progress;
 *   - otherwise copies fake_game.exe (next to this exe) to
 *     <data>\build\GabrielRecomp-game.exe and exits 0.
 * The command line goes to <data>\prepare_args.txt. */
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

int wmain(int argc, wchar_t **argv)
{
    const wchar_t *game = NULL, *data = NULL;
    wchar_t path[MAX_PATH * 2], src[MAX_PATH * 2], *slash;
    FILE *f;
    int i;

    for (i = 1; i < argc; i++) {
        if (wcsncmp(argv[i], L"--game=", 7) == 0)
            game = argv[i] + 7;
        else if (wcscmp(argv[i], L"--data") == 0 && i + 1 < argc)
            data = argv[++i];
    }
    if (!game || !data)
        return 5;
    swprintf_s(path, MAX_PATH * 2, L"%s\\prepare_args.txt", data);
    CreateDirectoryW(data, NULL);
    if (_wfopen_s(&f, path, L"w, ccs=UTF-8") == 0) {
        fwprintf(f, L"%s\n", GetCommandLineW());
        fclose(f);
    }
    printf("progress 0.000 Checking your copy\n");
    fflush(stdout);
    if (wcsstr(game, L"wrong")) {
        printf("wrong-input game That is not Van Helsing VU-041.\n");
        return 2;
    }
    Sleep(300);
    printf("progress 0.500 Recompiling the game code\n");
    fflush(stdout);
    Sleep(300);
    if (wcsstr(game, L"fail")) {
        printf("Linking failed\n");
        return 1;
    }
    GetModuleFileNameW(NULL, src, MAX_PATH * 2);
    slash = wcsrchr(src, L'\\');
    if (!slash)
        return 9;
    wcscpy_s(slash + 1, MAX_PATH * 2 - (slash + 1 - src), L"fake_game.exe");
    swprintf_s(path, MAX_PATH * 2, L"%s\\build", data);
    CreateDirectoryW(path, NULL);
    swprintf_s(path, MAX_PATH * 2, L"%s\\game", data);
    CreateDirectoryW(path, NULL);
    swprintf_s(path, MAX_PATH * 2, L"%s\\build\\GabrielRecomp-game.exe", data);
    if (!CopyFileW(src, path, FALSE))
        return 9;
    swprintf_s(path, MAX_PATH * 2, L"%s\\build\\prepared.json", data);
    {
        FILE *ready = _wfopen(path, L"w");
        if (!ready)
            return 9;
        fputs("{}", ready);
        if (fclose(ready) != 0)
            return 9;
    }
    printf("progress 1.000 Ready to play\n");
    return 0;
}
