Van Helsing - native PC version (GabrielRecomp), unofficial, work in progress
============================================================================

A native Windows version of Van Helsing (original Xbox, 2004), made by static recompilation.
It contains no game code and no game files. You need your own copy of Van Helsing for the
original Xbox. The installer checks the exact SHA-256 of default.xbe from the known USA,
Europe/Australia or original 741 build. The disc serial alone does not confirm compatibility.
A full playthrough is not verified for any copy.

Two ways to install
-------------------
A. On your own (no other program needed)
   1. Extract this folder anywhere you can write to (not Program Files). No admin rights.
   2. Start GabrielRecomp.exe. Its window opens.
   3. Choose (Disc image... / Browse folder..., or drop it on the window) your game, either
        - a disc image made from your original disc (.iso: a full disc dump or an xiso), or
        - the folder with the disc files (default.xbe with the data and media folders beside it).
      Your image or folder is only read, never changed.
   4. Press Install. Your copy is checked first; a different release is refused with the reason.
      Then the game files are copied into recompdata\game and the game code is built for your PC
      from your copy (a one-time step that can take a while). Nothing is downloaded.
   5. Choose your options and press Play Van Helsing, or use Save options without starting the game.

B. With RecompLauncher
   Add this game and run its Easy Setup with your disc image or folder; its Play button then starts
   the game with the options saved in recompdata\settings.ini. To see the options window from
   RecompLauncher, add --options to the game's launch options.

Options (defaults keep the original game behavior)
-------------------------------------
Resolution    Original 640 x 480, or 2x / 3x / 4x of it.
Wide screens  Black bars (the original 4:3 picture), blurred sides, zoom to fill (crops top and
              bottom) or stretch.
VSync         Waits for the monitor (no tearing).
Fullscreen    Starts in fullscreen; F11 or Alt+Enter switches in game.
Game language Original (English) or experimental Spanish for the Europe/Australia disc.
              Copies from other regions still run in English.
Launcher      Fireplace ambience and menu sounds are independent, off by default, and only play
              while the launcher is active. They continue through the launcher's file/folder
              pickers and installation progress, pause while another app is foreground (including
              if a picker remains open), and stop before the game starts. The fireplace uses an embedded recording and works offline.
              See ASSET-CREDITS.txt for sources and licenses.
"Restore defaults" resets the options. Use "Save options" to keep the changes for next time.

Where things go
---------------
The launcher uses the recompdata folder beside GabrielRecomp.exe (or the folder chosen by
RecompLauncher) for game files, builds, saves, logs and settings.ini.
To uninstall, delete this folder.

Known problems in this version
------------------------------
- No music yet. Ambience and sound effects play, but the sound is below the console's quality.
- Some shadows flicker.
- Some cutscenes stutter. Some can glitch or freeze, including a Hyde cutscene.
- A possible crash about 20 seconds after the Hyde fight, a music-loading loop after the Hyde fight that can cause stutter and FPS drops, a buggy line along the frame edges, solid black ground shadows at 2x internal scale (a workaround keeps small render targets, such as the 126x126 shadow map, at 1x), and the menu-audio pause in the pickers and during installation were found in testing. Fixes for them are in this version, but they have not been confirmed in play. Please send logs if they happen.
- Some items after the boss, including the 3D weapon preview in the inventory, are very dark.
- The Spanish option (Europe/Australia disc only) is experimental. Report any text or voice that is still English or wrong.
Logs for a bug report: recompdata\logs (last-run.log, prepare.log).
If the installer rejects your copy, share the "Copy check:" and error lines from
prepare.log, not your ISO or default.xbe. Remove any personal file paths before posting.
The "Copy check:" line itself contains only the input type, XBE checksum and sizes.

Needs
-----
Windows 10 or 11, 64-bit; a Direct3D 11 graphics card; about 3 GB free for the game copy and the build.

If Windows or your antivirus warns about GabrielRecomp.exe, see ANTIVIRUS.txt.

Van Helsing is a trademark of its owners. This project is not affiliated with them.
