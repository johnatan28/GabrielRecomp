@echo off
rem Escolhe a resolucao interna e abre o jogo (sessao isolada, som ligado, save da missao 1).
cd /d "%~dp0.."
title Van Helsing recomp - escolher resolucao
echo.
echo  Resolucao interna do jogo (a janela pode ter qualquer tamanho; F11 = tela cheia sem borda)
echo.
echo   1 = 480p   original, 640x480
echo   2 = 720p   1280x960
echo   3 = 1080p  1920x1440
echo   4 = 1440p  1920x1440 (mesma escala que 1080p)
echo   5 = 4K     3200x2400
echo.
choice /c 12345 /n /m "Escolha 1-5: "
set RES=480p
if errorlevel 5 set RES=4k
if errorlevel 4 if not errorlevel 5 set RES=1440p
if errorlevel 3 if not errorlevel 4 set RES=1080p
if errorlevel 2 if not errorlevel 3 set RES=720p
py -3 harness\vh.py play --res %RES% --seed logs/save_backup_play_1204_1907
echo.
pause
