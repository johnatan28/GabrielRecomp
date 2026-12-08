/* Test-only audio sink: records the UI's requested state without opening a device. */
#include <windows.h>
#include <stdio.h>
#include "vh_menu_audio.h"

static HWND test_foreground_window;

HWND vh_test_get_foreground_window(void)
{
    return test_foreground_window;
}

void vh_test_set_foreground_window(HWND window)
{
    test_foreground_window = window;
}

static void record_state(int ambience, int effects, int active)
{
    wchar_t path[MAX_PATH * 2];
    DWORD length = GetEnvironmentVariableW(L"VH_MENU_AUDIO_TEST_LOG", path,
                                            (DWORD)(sizeof path / sizeof path[0]));
    FILE *file;
    if (!length || length >= sizeof path / sizeof path[0])
        return;
    if (_wfopen_s(&file, path, L"a") != 0)
        return;
    fprintf(file, "%d %d %d\n", ambience, effects, active);
    fclose(file);
}

void vh_menu_audio_set(int ambience, int effects, int active)
{
    record_state(ambience, effects, active);
}

void vh_menu_audio_cue(int confirm)
{
    (void)confirm;
}

void vh_menu_audio_close(void)
{
    record_state(0, 0, 0);
}
