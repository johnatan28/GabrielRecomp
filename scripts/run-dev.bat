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
set RECOMP_KEYBOARD=1
rem Window presents through D3D11 (GDI StretchDIBits took ~40% of a core).
set RECOMP_D3D_PRESENT=1
if not exist logs mkdir logs
build\Release\GabrielRecomp.exe %* 2> logs\last-run.log
endlocal
