@echo off
rem Abre o Van Helsing para jogar (som ligado, save isolado copiado do save_backup_postboss).
rem Ao fechar o jogo, resume a sessao e guarda o save em logs\save_backup_play_<data>.
cd /d "%~dp0.."
title Van Helsing recomp - sessao de jogo
py -3 harness\vh.py play %*
echo.
pause
