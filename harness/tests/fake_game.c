/* Stands in for <data>\build\GabrielRecomp-game.exe in test_stub_options.py:
 * writes its command line and the video variables to <exe folder>\run.txt. */
#include <windows.h>
#include <stdio.h>

int wmain(void)
{
    static const wchar_t *const names[] = { L"VH_SCALE", L"VH_ASPECT", L"VH_VSYNC", L"RECOMP_FULLSCREEN",
                                           L"VH_GAME_LANGUAGE" };
    wchar_t path[MAX_PATH], v[256], *slash;
    FILE *f;
    size_t i;

    GetModuleFileNameW(NULL, path, MAX_PATH);
    slash = wcsrchr(path, L'\\');
    if (!slash) return 9;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), L"run.txt");
    if (_wfopen_s(&f, path, L"w, ccs=UTF-8")) return 9;
    fwprintf(f, L"cmd=%s\n", GetCommandLineW());
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        DWORD n = GetEnvironmentVariableW(names[i], v, 256);
        fwprintf(f, L"%s=%s\n", names[i], (n && n < 256) ? v : L"");
    }
    fclose(f);
    return 7;
}
