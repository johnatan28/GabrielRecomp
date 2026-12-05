@echo off
rem Chame ENQUANTO ve as sombras piscando: grava ~3 s de quadros do jogo para eu medir depois.
cd /d "%~dp0.."
title Marcar piscada
py -3 harness\vh.py mark --secs 3
timeout /t 4 >nul
