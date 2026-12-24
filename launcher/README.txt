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
   Add this game and run its Easy Setup with your disc image or folder. Its Play button opens the
   options window (video, game language, audio); press Play Van Helsing there to start the game.
   Options are saved in recompdata\settings.ini.

Options (defaults keep the original game behavior)
-------------------------------------
Resolution    Original 640 x 480, or 2x / 3x / 4x of it.
Wide screens  Black bars (the original 4:3 picture), blurred sides, zoom to fill (crops top and
              bottom), stretch, or native 16:9 (experimental: a wider view).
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
- Fixed in 0.2.0: a freeze in which the picture stopped while the music went on, cutscenes in which the picture
  stood still or jumped back at camera changes, and the thin line at the left edge above 1x.
- Changed in 0.2.0 and measured in test runs, but not confirmed by players yet: frame rate in fights and in
  fullscreen, music and sound levels, moving shadows, the dark 3D weapon previews in the inventory, and stutter and
  crackling sound, mainly when other programs keep the PC busy. Please report what you see and hear.
- Fixed in 0.1.3 and now measured in test runs, also not confirmed by players: the crash and the music-loading
  loop around the Hyde fight.
- Still open: a freeze at the chandelier in the first level (the freeze fixed in 0.2.0 can happen right after that
  jump, but the player's log was never seen), and the selected weapon not being highlighted, which could not be
  reproduced. A log and a picture would help.
- Native 16:9 is experimental.
- Scoreboard in the main menu does nothing: it needs the original Xbox Live, which closed in 2010.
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
