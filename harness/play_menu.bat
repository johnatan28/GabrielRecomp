@echo off
rem Escolhe a escala interna e o preenchimento da janela e abre o jogo (sessao isolada, som ligado, save da missao 1).
cd /d "%~dp0.."
title Van Helsing recomp - escolher qualidade
echo.
echo  ESCALA interna (a cena fica mais nitida; as sombras do jogo ficam na resolucao original)
echo.
echo   1 = 1x  480 linhas, original         (leve)
echo   2 = 2x  960 linhas  RECOMENDADO      (sem custo medido, 59 fps)
echo   3 = 3x  1440 linhas                  (PESADO em luta com efeitos: caiu para 27 fps)
echo   4 = 4x  1920 linhas                  (so para testar; mais pesado ainda)
echo.
choice /c 1234 /n /m "Escolha a escala 1-4: "
set SC=1
if errorlevel 4 set SC=4
if errorlevel 3 if not errorlevel 4 set SC=3
if errorlevel 2 if not errorlevel 3 set SC=2
echo.
echo  PREENCHIMENTO da janela (o jogo e 4:3; numa tela larga sobram barras pretas)
echo.
echo   1 = barras pretas, imagem original
echo   2 = fundo desfocado nas laterais     RECOMENDADO (nada cortado, nada esticado)
echo   3 = zoom: preenche cortando em cima e embaixo (corta parte do HUD e do personagem)
echo   4 = esticar: preenche alargando a imagem
echo.
choice /c 1234 /n /m "Escolha o preenchimento 1-4: "
set AS=fit
if errorlevel 4 set AS=stretch
if errorlevel 3 if not errorlevel 4 set AS=zoom
if errorlevel 2 if not errorlevel 3 set AS=blur
py -3 harness\vh.py play --set VH_SCALE=%SC% --aspect %AS% --seed logs/save_backup_play_1204_1907
echo.
pause
