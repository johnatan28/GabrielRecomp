/* The window of GabrielRecomp.exe when it is started on its own (double-click,
 * RecompLauncher with Easy Setup skipped) or with --options:
 *   1. Install: when the game is not built yet, asks for the player's disc
 *      (.iso/.xiso image or the folder with its files) and runs the setup step
 *      (runtime\prepare\prepare.py, the same one RecompLauncher runs) with a
 *      progress bar. Nothing is downloaded; the game is built from that copy.
 *   2. Options: resolution, wide screens, vsync, fullscreen; Play.
 * Plain Win32, no resources besides the visual-styles manifest, so it builds
 * the same with MSVC and llvm-mingw. */
#ifndef VH_OPTIONS_WINDOW_H
#define VH_OPTIONS_WINDOW_H

#include <wchar.h>

typedef struct {
    const wchar_t *dir;   /* the release folder (holds runtime\) */
    const wchar_t *data;  /* the data folder (build, game copy, saves, settings) */
    const wchar_t *ini;   /* <data>\settings.ini */
    int built;            /* <data>\build\GabrielRecomp-game.exe exists */
} VhWindowArgs;

/* Saves the settings when Play is pressed. 1 = play, 0 = quit. */
int vh_options_window(const VhWindowArgs *args);

#endif
