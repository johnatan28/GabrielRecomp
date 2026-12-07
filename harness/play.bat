@echo off
rem Lancamento bloqueado: copia de save nao isola imagens de particao.
rem Ao fechar o jogo, resume a sessao e guarda o save em logs\save_backup_play_<data>.
cd /d "%~dp0.."
title Van Helsing recomp - sessao de jogo
py -3 harness\vh.py play %*
echo.
pause
