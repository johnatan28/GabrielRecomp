/* The options window of GabrielRecomp.exe: shown when the program is started
 * on its own (double-click, or RecompLauncher with Easy Setup skipped), or
 * with --options. Plain Win32, no resources besides the visual-styles
 * manifest, so it builds the same with MSVC and llvm-mingw. */
#ifndef VH_OPTIONS_WINDOW_H
#define VH_OPTIONS_WINDOW_H

#include <wchar.h>

/* ini: <data>\settings.ini; data: the data folder (opened by a button);
 * built: whether <data>\build\GabrielRecomp-game.exe exists (Play is off
 * when not). Saves the settings when Play is pressed. 1 = play, 0 = quit. */
int vh_options_window(const wchar_t *ini, const wchar_t *data, int built);

#endif
