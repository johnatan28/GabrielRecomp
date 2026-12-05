@echo off
rem Alternativa ao F8 dentro do jogo: grava ~3 s de quadros do jogo aberto por um atalho Van Helsing.
cd /d "%~dp0.."
title Marcar piscada
py -3 harness\vh.py mark --secs 3
if errorlevel 1 (
  echo.
  echo NAO GRAVOU. O jogo precisa estar aberto por um atalho "Van Helsing - Jogar", "Jogar 2x HD" ou "Escolher resolucao".
  echo Mais facil: dentro do jogo, aperte F8 na hora em que a sombra piscar.
  pause
) else (
  timeout /t 4 >nul
)
