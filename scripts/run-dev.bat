@echo off
rem GabrielRecomp - developer run with the bring-up flags that reach gameplay.
rem Run from the repo root after building (build\Release\GabrielRecomp.exe).
rem Needs your own dump in game\ (default.xbe + data\ + media\).
setlocal
set RECOMP_PB_EXEC=1
set RECOMP_PB_WALK=dma
set RECOMP_TITLE_KEVENTS=1
set RECOMP_VBLANK=paced
set RECOMP_AC97_READY=1
set RECOMP_USB=1
set RECOMP_ASYNC_IO=1
set RECOMP_FB_WINDOW=1
rem Frame rate and draw count in the title bar.
set RECOMP_WINDOW_STATS=1
set RECOMP_KEYBOARD=1
rem One guest thread runs guest code at a time, as on the console's single CPU.
rem Without it the title's sound thread and main thread race; the prologue's end
rem (after Hyde) corrupted state and crashed in two different places.
set RECOMP_GUEST_LOCK=1
rem Contiguous memory off the image's physical pages (the USB model wrote into .data).
set RECOMP_CONTIG_AVOID_IMAGE=1
rem The D3D11 renderer presents on the window itself. Internal resolution:
rem set VH_SCALE=2
if not exist logs mkdir logs
if exist logs\last-run.log copy /y logs\last-run.log logs\prev-run.log >nul
build\Release\GabrielRecomp.exe %* 2> logs\last-run.log
endlocal
