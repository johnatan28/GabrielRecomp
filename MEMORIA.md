# MEMORIA — vanhelsing-recomp (GabrielRecomp)

Estado por marcos. Sem segredos. Atualizar a cada marco e antes de encerrar.

## Estado atual — 23/12/2026 (candidata 0.1.4)

Autorizado: editar o worktree. **Sem push, tag ou release sem OK do usuário.** Checkpoint anterior às mudanças: `logs/checkpoints/20261222-antes-correcoes/`.

**Autorizado pelo usuário em 22/12, 16h45:** abrir o jogo pelo `lab.py` isolado (a trava do `harness/README.md` continua valendo para `run`, `bug verify`, `session start` e `play`) e commit local, sem push.

**Autorizado pelo mantenedor em 22/12, 18h30:** abrir a build antiga, só no laboratório isolado (controle de VH-002/003). Testes feitos pelo agente não substituem a palavra dele nos bugs `needs_human`.

| Bug | Estado | O que foi feito / o que falta |
|---|---|---|
| VH-006 sombras | fix-unverified | Polygon offset (ZBIAS) no executor e no D3D11. Pixels da sombra andando: salto mediano por quadro 36,9% sem, 0,07% com. No portão, a ponta da sombra é serrilhada na 0.1.4 e inteira na nova. Falta o olho do usuário |
| VH-010 arma escura | fix-unverified | Culling por face + strips com winding correto. A/B visual claro (`cull`/`nocull`). No beco, com só essa chave trocada, nada some: sai apenas uma faixa clara na parede direita, defeito antigo. Os nomes escuros do Armory são regra do jogo (glifos insuficientes): provado em `22171447-boss2` trocando só o contador na RAM Na própria v0.1.3 (`22231631-o13j`) as pistolas do inventário são uma silhueta preta; na nova (`22231818-n11j`) aparecem |
| VH-012 FPS 3x/4x | fix-unverified | Pixel shader especializado por combiner, compilado em thread. Beco em 4x: mínimos de 43–44 FPS viram 57–60 |
| VH-001 música | fix-unverified | A música sempre tocou, mas 6 dB baixa. Mixagem agora usa os ganhos medidos do DSP do próprio jogo (+6,0 dB na mistura final) |
| VH-009 som | fix-unverified | Cancelador de diafonia dos sons 3D reproduzido (resíduo 0,26%). Reverb remedido com ruído longo: na catedral, no Hyde e na vila o programa do console não solta cauda nenhuma (silêncio 30 ms após o corte); o que falta é uma cópia filtrada de 5 ms, 29 dB abaixo. Outras salas não medidas |
| VH-008 engasgos | fix-unverified | Cutscenes do telhado (inteira) e do trem (primeiros 66 s) em 1x com o PC livre: nenhum quadro acima de 25 ms (`22175018-roofB`). Com outro programa pesado abrindo, o telhado caiu a 22 FPS (`roofA`): é disputa de CPU. Relógio de 60 Hz agora com prioridade máxima (`RECOMP_VBLANK_PRIO=15`): maior intervalo 17,6 ms contra 24,8 ms; menos quadros perdidos sob carga pesada **não** ficou provado (305 contra 261). Falta medir em 2x ou mais com o PC livre. Log sem buffer segurava ~35 ms a cada 10 s: corrigido. Pausas de 100–280 ms em checkpoint/troca de cena são do jogo; a rotina tipo DES é só 7/24 e 7/26 das amostras nas duas maiores, e o código gerado já é `-O3` **Processo agora em prioridade acima do normal** (`VH_PRIORITY=normal` desliga): com 16 processos ocupando a CPU, 59 FPS contra 4 e 11 (`pr4`) |
| VH-014 seleção | open | Não reproduzido: o destaque existe na build antiga e na nova. O quadro rastreado durante a troca (`22165607-unh`) só usa triângulos e strips. Falta captura de quem relatou ou do console Na própria v0.1.3 o destaque também existe (`o13w`, `o13j`). Hipótese a perguntar a quem relatou: a prévia preta do VH-010 é que pareceu falta de destaque |
| VH-013 lustre | open | Não reproduzido: travessia completa até a galeria oposta e a cutscene `hyderafters` (`22171017-lustre`), sem travar; só uma pausa de 216 ms no autosave. A própria v0.1.3 também atravessa sem travar (`22230344-o13a`). Falta o log de quem relatou |
| VH-004 borda | fix-unverified | 273 capturas sem linha espúria |
| VH-003 crash pós-Hyde | fix-unverified | **Controle feito em 22/12:** a build antiga caiu 3 de 3 vezes ao sair do Armory quando o buffer USB cai sobre a imagem (`HCCA=00102000`), com a assinatura do relato (`cb1`, `cf1`, `cf2`); as builds novas passaram 7 de 7 (p = 0,008). Só falta o carimbo do harness, barrado pela trava |
| VH-002 loop pós-Hyde | fix-unverified | **Loop reproduzido na build antiga** (`22223632-lo1`): uma ida a Main Menu > Continue antes da luta e `HCCA=00102000` deram 854 aberturas de `xmu0_6` em ~60 s e depois queda. A mesma rota na fix11 com 1, 2 e 12 recargas (`na1`, `na2`, `na12`): 1 abertura, sem queda. Só um run mostra o loop, e ele começa na abertura da luta, não depois do chefe como no relato |
| VH-015 Scoreboard | fix-unverified | Novo, achado em 22/12: o item fechava o jogo (chama `stats.xbe`, da Xbox Live). Agora é ignorado, como no próprio código do jogo. Testado na EU/AU (`sel3`) e na US (`22235648-us2`) |

- **Pacote 0.1.4, como refazer:** `cmake --build build-llvmmingw`; `py -3 launcher/package.py --version 0.1.4 --gen ../vanhelsing-recomp/src/recomp/gen --deps ../vanhelsing-recomp/tools/release-deps --toolchain ../vanhelsing-recomp/tools/llvm-mingw-20261202-ucrt-x86_64` (sem os três caminhos ele para com `FileNotFoundError`). Depois, para cada disco: `runtime/python/python.exe -X utf8 runtime/prepare/prepare.py --game rc/<us|eu>/game --data rc/<us|eu> --runtime <runtime>`, em `scratch/vhfix`, uns 11 min por edição.
- **Pacote final montado em 23/12, 00h36, do commit `2af345e`:** `dist/GabrielRecomp-v0.1.4-windows-x64.zip`, 95798649 bytes, SHA-256 `2fb40049807f5af46983ea447ed9cf1ad4af7506944ac2f5d23aeb8e3f23a82e`. **Parado a pedido do usuário durante a preparação das edições: refazer as duas.** O pacote anterior (`0.1.4-ebc433e6c753b6c2`, sem o conserto do 16:9) teve a edição US jogada do Hyde até a missão 1, 377,6 s, saída 0 (`22234956-us1`).
- **16:9 nativo (`a0d51ba`):** o filtro cinza do menu e da pausa cobria só o meio 4:3, com a cena espremida, e os vídeos saíam esticados. Corrigidos no desenho, só com o 16:9 ligado; conferidos em `23002403-wf1` (vídeo, menu) e `23002648-wf2` (pausa, inventário, opções).
- **Varredura das salas:** as 90 salas que existem no disco EU carregaram sem queda (as duas últimas, `CD_R04A` e `OL_R05`, em `23003148-t2r`); `OL_R10` está na lista do jogo, mas não no disco. A campanha inteira, do início ao fim, ninguém jogou nesta versão.
- **Cuidado nas notas:** a queda e o loop do Hyde e a linha das bordas (VH-002/003/004) já saíram corrigidos na v0.1.3 (`1dc1bfe`, 30/11). A 0.1.4 traz só a prova em teste. README e LEIA-ME corrigidos em `2af345e`.
- **Pacote para o usuário testar (antigo, sem as correções da noite de 22/12; trocar pela candidata):** `Documentos/Hermers Projects/GabrielRecomp-Teste-2212/` (atalho "Van Helsing - Teste 22-12"; 2x/3x/4x; build `0.1.4-lab-77a6b1b8fecdf165` desde 22/12 18h; a anterior, `002d4feb95cb857d`, está em `logs/lab/20261222/bin-fix8/`). O LEIA-ME lista o que conferir. Fumaça em 3x da build nova: `20261222-210138-smoke-3x-7ca12e`, saída 0, 50–56 FPS com o Path of Exile aberto. A anterior deu 60 com o PC livre; as duas não foram comparadas em 3x nas mesmas condições.
- **Arquivos mudados:** `src/gpu/d3d11_backend.c`, `src/gpu/vh_raster_policy.h` (novo), `src/main.c`, `harness/tests/raster_policy_test.c` (novo), `harness/tests/test_graphics_policies.py`, `harness/bugs/*.toml`, `tools/patches/` (patch regenerado e provado: clone limpo + apply = árvore em uso, 14 arquivos).
- **Testes (23/12, código do pacote final):** harness 165 OK (1 skip), launcher 23 OK. O aviso `unimpl_known` na revisão EU/AU era falso: a rotina USB com `cli`/`sti` (seção XPP, 275 bytes idênticos) fica 0x380 adiante; endereços acrescentados em `checks.py`.
- **Revisão do diff de hoje (nenhuma mudança de código):** device D3D11 aceita criar shader em outra thread; todo desenho define o rasterizador; quads, fans e strips com o mesmo winding; saída de áudio com clamp; `ExitProcess` e `_exit` gravam o log em buffer (5 de 5; o controle com `TerminateProcess` perde 5 de 5: `tools/exitflush.c` no laboratório); até 16 shaders por run e nenhuma falha em 5 logs. O menu do pacote aceita 4x (conferido no código; pelo pacote só a 3x foi executada).
- **Commits locais de 22/12, branch `fix/vh-playtest-widescreen`, sem push:** primeiro o que estava pendente de 21/12 (16:9 experimental, leitura sem bloqueio, métricas do harness), testado sozinho; depois as correções de 22/12; por último o relógio de 60 Hz e os registros da noite.
- **Chaves de comparação:** `VH_PS_GENERIC=1`, `VH_NO_CULL=1`, `VH_NO_POLY_OFFSET=1`, `RECOMP_APU_MIXDOWN=xbox`, `RECOMP_VBLANK_PRIO=0` voltam ao comportamento antigo; `VH_OFFSET_STATS=1` e `VH_GPU_TIME=1` medem.
- **Medição 2x/3x/4x com o PC livre (`f2x`, `f3x`, `f4x`):** luta, telhado, trem inteiro e missão 1 em 59–60 FPS; 2 a 7 quadros acima de 34 ms em 255 s.
- **Seletor de fases dos desenvolvedores:** `fases.py` (abre o DEBUG ROOM MENU pela pausa, trocando ids na RAM) e `tour.py`/`tour.sh` (visita as 91 salas: carrega, pula cena, luta invulnerável, fotografa, conta erros). Endereços EU/AU; servem também na v0.1.3.
- **Controle antigo:** `labold.py` (AppContainer com sonda de contenção na pasta real), `ctl_full.sh`.
- **Em estudo:** `RECOMP_FLIP_PACING` está desligado; menus, pausa e partes de cenas passam de 60 FPS (até 120) em monitor rápido. Medir ligado antes de adotar.
- **Evidências e laboratório (fora do git):** `logs/lab/20261222/` — logs e capturas por run, `tools/lab.py` (AppContainer), `live.py`/`combo.py`/`drive.py` (jogar ao vivo por arquivo; mira = RT, checar/gancho = B, pulo = A), `roof.sh` (vence o Hyde e vai até a missão 1 sozinho), `ab.py`/`prio.py` (A/B dentro da mesma partida), `poke.py` (lê e escreve a RAM do guest), `seed_posthyde` (save depois do Hyde, ainda não aberto), `tools/dsp/` (banco que roda o GP/EP do jogo no interpretador do xemu; GPL, só laboratório).
- **Tentado e descartado:** acordar threads só em espera que bloqueia (`kernel_sync.c`): 250 ms contra 261 ms, ruído.
- **Trava do harness:** continua em vigor para `run`/`play`. As execuções foram feitas por `lab.py`, com escrita isolada por AppContainer e saves descartáveis.
- **Próximos passos:** (1) preparar US e EU com o pacote final; (2) `full.sh` em cada uma, a EU com o PC livre; (3) trocar o binário do pacote de teste do usuário (`input/GabrielRecomp-game.vhbin`, `BUILD` e `EXE_HASH` em `playtest.py`, `inputs.json`, LEIA-ME); (4) preencher as lacunas `{{...}}` de `dist/RELEASE-NOTES-v0.1.4.md`; (5) do usuário: ouvir a música e o som, ver sombras e arma, e autorizar push, tag e release. Opcional: varrer as 90 salas no binário EU final, ~70 min.

## Pausa de 21/12 (histórico)

Em 21/12 o subagente `sa-0-2409db47` foi interrompido durante varredura offline e seu processo em segundo plano `proc_72fe2f56c5a2` foi encerrado. Antes de retomar, examinar resultados parciais e verificar eventuais processos filhos próprios; não tratar saída parcial como varredura completa. Transcrição: `%LOCALAPPDATA%/hermes/cache/delegation/live/deleg_904c75fc/task-0.log`. Preservar arquivos, não iniciar jogo. Nenhuma release, push ou commit autorizado.

## Retomada Terra — análise offline de sombras (21/12/2026 local)

- `harness/vhlib/flicker.py` podia formar falsos blinks juntando quadros separados por buracos na numeração ou por frame descartado de tamanho diferente. Agora limita as trincas a quadros consecutivos na entrada e nos números; o relatório expõe também os números reais dos quadros centrais. `worst_frames` mantém índices de início de trinca da entrada, que podem diferir dos antigos índices filtrados quando havia quadros de tamanho distinto. Testes específicos: 15 OK, incluindo lacunas, duplicatas, ordem reversa e trinca válida após tamanho incorreto. Não é correção do jogo.
- Reanálise offline dos BMPs históricos de `vanhelsing-recomp/logs/harness/sessions/p1205_1135/dump/`: `mark07` 61 frames, máximo 2,3562% pixels, 38 blocos, quadros centrais 443/430/458/457/456; `mark08` 70 frames, máximo 0,2276%, 36 blocos. Métricas diferentes não provam causa; blocos são da imagem toda. Região local prévia: 20 saltos em 60 pares para mark07, zero em 69 para mark08; recorte e controles documentados em `logs/harness/evidence/vh006-f8-review/` do projeto principal. Confirmar detector com a cena humana atual antes de usá-lo como gate.
- Revisão independente encontrou ambiguidade de índices no relatório e pacing enganoso com arquivos repetidos; a medição agora também é descartada se qualquer intervalo temporal for zero ou negativo (pode rejeitar timestamps de baixa resolução). Testes RED→GREEN: 17 testes específicos passaram; revisão final independente sem falha concreta. Suíte completa após a última alteração: 164 testes, 1 skip, com ResourceWarnings de subprocessos; launcher 23, 6 skips.
- Capturas antigas: 336 pontos por braço, seis fragmentos de alpha positivo, todos com gaps pequenos; não foi encontrado controle de oclusor separado. Os scripts arquivados sobrescrevem evidências, não executar diretamente. RenderDoc 1.47 portable recuperado em `scratch/vh006-renderdoc-147`: SHA-256 ZIP `b51712e58d40066b34ca30c7869d15f72e4b5c001b2d92232f6783a636d5a3c1`, assinatura GPG íntegra e fingerprint conferido com site oficial; `renderdoccmd version` confirmou commit b0e1370309f7d7bf986a73830446ca39d9b8c1fd. Existem variantes seletivas `sweep_bias_20261206_153357/b0/variant.rdc` e `bm6/variant.rdc` (bias 0/-6), não são as antigas de -1000. Probe independente `scratch/vh-rdprobe-8bcht0mj/results.json`: dois pixels em ambas variantes, evento 13058, pre-depth idêntico; b0 falhou depth, bm6 passou, sem alteração dos RDCs. Não prova oclusão nem correção. Varredura exploratória delegada em scratch novo, sem game/saves; critério alpha>0 e gap>1e-6, pontos x=400..800/y=500..800, passo 10, com histórico completo dos candidatos.
- WPR lista perfil GPU, mas sessão não está elevada e não foi iniciada gravação. Não se demonstrou acesso aos eventos de AppContainer ou correlação GPU/Present. A opção é qualificar um trace externo em processo descartável, sem assumir permissões nem afetar sessões existentes; não pedir playtest até estar pronto. Sem mudanças no dispositivo, executável, instalação ou saves.

## Playtest humano 2×/3× — VH-012 (20/12/2026 local)

- `20261221-011006-jogo-2x-f83004` e `20261221-010800-jogo-3x-187ef3` terminaram 0, com raízes verificadas e mídia/seed inalterados. Mesmos hashes de build `0.1.4-cb89ff194123c35d` e checkpoint, mesma RTX, back buffer 1280×960, 16:9, VSync off e readback não bloqueante. IDs em UTC. Arquivo bruto, comparação e script: `logs/verification/2026-12-20-vh012-playtest-ready/manual-ab/` e `compare_manual.py` no diretório pai.
- Recorte conservador: janelas inteiras entre a primeira abertura de `xmu0_6.xib` e a primeira abertura posterior de `M01/VV_R02.GRP.bin`. Exclui menu, intro e janelas que cruzam marcos; não sincroniza câmera/inputs. **2×, quatro janelas: 59,4–59,5 FPS, readback 0,08 e DXGI Present 0,15–0,16 ms/flip. 3×, duas janelas: 38,7–39,1 FPS, readback 0,04 e DXGI Present 8,65–9,25 ms/flip** (apresentação total 8,66–9,26). É espera medida do host dentro da chamada, não prova da origem da fila ou de um defeito no DXGI.
- Próximo diagnóstico de `VH-012`: separar trabalho da GPU de espera de apresentação/fila com instrumentação sem espera no caminho medido. Sem alteração de renderizador nem publicação. `VH-006` segue aberto: o usuário confirmou que as sombras continuam piscando, sem especificar a escala ou o trecho. A telemetria não registra a sombra.

## Pronto para playtest manual 2×/3× — VH-012 (20/12/2026 local)

- Atalho `Van Helsing - Teste 2x e 3x` na Área de Trabalho, apontando para `Documentos/Hermers Projects/GabrielRecomp-VH012-Teste/Jogar teste.cmd`. Build EU/AU de telemetria `0.1.4-cb89ff194123c35d` preservada byte a byte no `.vhbin`, sem lançamento direto no Explorer. Não usar executáveis soltos. Nada publicado; pacote e registro do RecompLauncher intactos.
- Windows Sandbox iniciou, mas o probe foi recusado por Device Guard. Não houve alteração de política: os launches qualificados usam AppContainer nativo sem capabilities, verificação do token antes de retomar, mídia de teste em leitura, raízes descartáveis de cada rodada, logs e GPU física. Confirmados independente do patch experimental de caminhos; o SAFETY STOP do harness e de lançamentos sem contenção permanece.
- Qualificação final: `20261221-010206-smoke-2x-32fc3d` e `20261221-010248-smoke-3x-df408a` (IDs UTC). Mesma RTX 2070 SUPER, back buffer 1280×960, 16:9 nativo, VSync off, readback não bloqueante; três intervalos por escala com chamadas DXGI; `SaveData0` abriu com sucesso, XAudio2 iniciou e fechamento saiu 0. Seis partições, logs e cache descartáveis, 238 arquivos de mídia e 10 do seed inalterados; auditadas as duas instalações antes/depois. Evidência em `logs/verification/2026-12-20-vh012-playtest-ready/` e `runs/qualification-20261221-010327.json` no pacote local.
- Próximo marco é o relato humano: 2×, depois 3×, mesmo slot e mesma luta dos esqueletos, sem redimensionar. Cada execução `jogo-*` gera `run.log`; analisar janelas completas dentro do combate e comparar o split DXGI. Os smokes são de lançamento/abertura do save, não benchmark da luta. `VH-006` continua sem confirmação de correção.

## Diagnóstico de caminhos mapeados — VH-012

- Clone isolado `vh012-mapped-paths/toolkit` em `37b61d5` com patch do projeto + `xboxrecomp-mapped-paths.patch` (delta local, não aplicado ao checkout de trabalho). `-DXBOXRECOMP_REQUIRE_MAPPED_PATHS=ON` rejeita paths do guest sem regra e init sem as raízes locais explícitas. Default e EXE EU/AU anterior intactos. Biblioteca x64 `291bab0b…` compilada e exercitada por três repetições de cinco casos, com save sintético em `UDATA`, refusas e sentinelas; controle legado também passou. Evidência e patch em `logs/verification/2026-12-20-vh012-mapped-paths/`.
- Sem gameplay ou teste nativo. A camada `kernel_file.c` de caminhos relativos a `RootDirectory` e renomeação não passa exclusivamente pelo tradutor; outros destinos de escrita não estão qualificados. Próximo marco: verificar a fronteira dessas operações com arquivos descartáveis e validar contenção do executável inteiro antes de integrar o patch à build EU/AU ou liberar a matriz 2×/3×. SAFETY STOP preservado.

## Build EU/AU de diagnóstico — VH-012

- Build local `0.1.4-cb89ff194123c35d`, EXE `f55b9bfc3945f3d6985833753a0c9ac05ecf9d44ddab04fea0c3d3783fcce809`, em `vh012-eu-au-dxgi-crlf/data/build` na scratch. Prepare real com 57 gerados conferidos, `main-eu-au.o` e telemetria DXGI ligados, reuso conferido. Os 238 arquivos da cópia EU/AU conferem com a fonte; não houve alteração na instalação nem cópia de saves. O primeiro preparo rejeitou só `recomp_types.h` (LF em vez de CRLF); retry restaurou os bytes do template fixado apenas no staging, sem afrouxar o gate. Reprodução/evidência: `logs/verification/2026-12-20-vh012-eu-au/`.
- O probe isolado com o objeto real de partições passou (6 imagens e sentinela intacto), mas o fallback de caminhos não reconhecidos do toolkit ainda não estabelece confinamento do processo. SAFETY STOP mantido, sem gameplay ou dados novos de FPS. Revalidar hash e política de escrita antes do primeiro teste de jogo; o pacote instalado de 17/12 não foi substituído.
- Um par histórico 2×/3× (`261205-001037-mission1-save-ghd2`, `261205-001400-mission1-save-ghd3`) foi descartado como prova de ganho: com mesmo script cronometrado, as capturas finais mostram combate em 2× e personagem descendo escada em 3×. A próxima coleta precisa confirmar a mesma luta antes de comparar as janelas.

## Playtest 2026-12-20 — sombras e fila da release

- Johnatan testou 2×, 3× e 4× e ainda observou o defeito nas sombras nas três escalas. `VH-006` continua aberto. O último log do RecompLauncher foi arquivado em `logs/harness/playtests/261220-234121-vh006-shadow-4x/`: confirma 4× e 16:9, com zero `offscreen-last flips` nas nove janelas; não registra os pixels nem identifica o momento exato da falha. Não havia logs novos separados de 2× e 3×. Nenhum launch nesta sessão; SAFETY STOP mantido.
- A `.gitattributes` que tira o harness da barra de linguagens fica na branch `chore/github-language-stats` (`75cf0de`). Conforme decisão do usuário, incorporar junto com a próxima release autorizada do GabrielRecomp, sem publicar isoladamente. Não misturar com alterações de gameplay ao retomar esse commit.

### Prioridade de performance: escalas internas (VH-012)

- O controle humano em 1× registrou 58,6–59,9 FPS após as primeiras três janelas e o 4× comparado registrou 24–32,3. No 4× de 20/12, a faixa tardia foi 20,2–27,7 FPS; a pior janela anotou 33,68 ms/flip na apresentação total contra 0,04 ms de readback. Não é um replay sincronizado e ainda faltam janelas comparáveis de 2× e 3×: o relato visual de sombras não mede FPS. `present` legado não mede só a chamada DXGI.
- A primeira intervenção é medir a mesma luta em 2× e 3× com janela, 16:9, VSync e readback fixos, usando 1× de controle e 4× de estresse. Versão correta da build com contador DXGI e isolamento de escrita são pré-requisitos. Comparar janelas completas da luta e tempos de quadro separadamente de captura visual. Não mudar a configuração padrão, a escala durante a partida nem o pipeline de sombras antes de identificar a etapa que muda com a escala.
- Travadinha reportada perto do logo inicial (provavelmente `LOGO_VUG.XMV`) anotada em `VH-008`. Os três logs têm gap de ~1,067 s antes do logo e outro de ~483 ms depois de abrir `gameintro.XMV`, este quase todo fora do backend tanto a 1× como a 4×. Não há vídeo sincronizado que ligue o relato a um dos eventos. Tratar separadamente de VH-012 e VH-006.

## Retomada 2026-12-20 — VH-012: medir a chamada DXGI

- `v0.1.3` segue como release pública; `0.1.4-7a71425672f2b937` continua só no playtest local. O último log ativo é idêntico ao 1× de 17/12 mesmo com o pacote já configurado para 2×/16:9/VSync off/readback não bloqueante. Sem nova medição 2×; `VH-012` continua aberto.
- O contador histórico `present` engloba preparação, blit e `IDXGISwapChain1_Present`; os 26,03 ms/flip em 4× não podem ser atribuídos só à chamada. A build nova cronometra a chamada e registra quantas foram feitas, sem alterar renderização ou configurações. O `triage` mantém compatibilidade com os logs anteriores.
- Build isolada x64 passou com toolkit `37b61d5` reaplicado do zero. Saída `vh-dxgi-telemetry-20261220/out` na scratch do Hermes; jogo com gerados 741, host EU/AU compilado como objeto (não é pacote europeu atualizado), stub linkado. Harness: 158 casos, 1 pulado; launcher: 23 casos, 6 pulados. Evidência: `logs/verification/2026-12-20-vh012-dxgi/verification.md`.
- SAFETY STOP mantido; sem launch, troca do pacote instalado ou alterações nos saves. Próximo marco: validar isolamento de escrita do artefato exato e medir a mesma luta a 1×/2×/4× em uma cópia do checkpoint. Não publicar o executável com código gerado.

## Checkpoint de retomada — widescreen e relatos públicos

- Worktree `gabrielrecomp-playtest-widescreen`, branch `fix/vh-playtest-widescreen`, base `8130094`. Alterações locais, sem commit, push ou release. Preservar este worktree e o SAFETY STOP do harness.
- Widescreen: `VH_ASPECT=native` / `Native 16:9 (experimental)` no launcher, 4:3 continua padrão. A rotina original de 16:9 fica em `0x74C00` (741/USA) e `0x74C50` (EU/AU); ela altera projeção e dimensões lógicas. `src/vh_widescreen.h` confere a assinatura e os valores iniciais antes de aplicar o estado. Testado offline com as três edições e mutação da assinatura, sem iniciar o jogo. Falta conferir FOV, HUD, menus e vídeos em execução.
- FPS: `VH_READBACK=nonblocking` é um candidato opt-in. O padrão fica intacto; a telemetria separa tempo de readback e apresentação. `vh.py triage` confirmou no log antigo a janela de 30,5 FPS com 17,20 ms/flip em `sync`, sem identificar a cena. Não há medição de ganho. `VH-012` (segundo mapa), `VH-013` (lustre) e `VH-014` (seleção de armas) seguem abertos.
- Build x64 bem-sucedida com `GabrielRecomp`, `GabrielRecompEuHost` e `GabrielRecompStub`: cache `vh-playtest-pinned-ninja`, toolkit isolado `vh-toolkit-playtest-8130094` em `37b61d5` com o patch do projeto. Para reproduzir: LLVM-MinGW no `PATH` (windres), `VH_MINGW_XAUDIO2_8` explícito, caminhos nativos `C:/...` no Git, `XBOXRECOMP_DIR` apontado para o toolkit isolado e `VH_GEN_DIR` para a saída local do 741. Não publicar o executável com código gerado. Harness: 157 testes (1 skip); launcher: 23 (6 skips); `git diff --check` passou antes deste checkpoint.
- Ao retomar: conferir `git status` e o cache; revisar o diff em separado. Antes de qualquer gameplay, comprovar isolamento de escrita para o binário exato, sem usar saves reais. Depois, reproduzir a mesma rota do segundo mapa em 1× e 4× e comparar readback padrão/experimental com VSync fixo. Obter logs e passos do lustre e da seleção de arma. Não marcar bug corrigido sem run ID e, se visual, confirmação humana. Não há disparo automático configurado.

## Playtest local no RecompLauncher

- Pacote `0.1.4-7a71425672f2b937`, ZIP SHA-256 `ed8fb04c5c891c5b883a87668e3472be41e545747053ef9a3cdec1f52023996a`; sem release pública. Candidato registrado via GUI como `GabrielRecomp 0.1.4 PLAYTEST (local)` em `D:/Jogos/gabrielrecomp-playtest/pacote`. Registro conferido na biblioteca e na aba Desenvolvedor (manifesto, args, saves e setup reconhecidos).
- Cópia local do disco EU/AU (`prepare.py --check` passou) e 16 arquivos de save copiados e conferidos por hash, sem links. Arquivos originais conferidos intactos após a cópia. `settings.ini`: 4×, VSync desligado, `fit`; `prepared.json` ausente antes de Configuração fácil. Não executei o stub nem o jogo. Após o usuário concluir o setup, conferir `prepared.json`, hash do exe e log de prepare antes de validar gameplay.

- Playtest humano 2026-12-17: relatados ~30 FPS, queda para 18 e barras laterais. O setup terminou com `Ready to play` em EU/AU; SHA-256 do exe bate com `prepared.json` da build `0.1.4-7a71425672f2b937`. A sessão era 4×/VSync off/`aspect=fit`; não há mensagem de ativação de 16:9, e o readback experimental não foi selecionado na configuração de teste. `vh.py triage`: 11 janelas, mediana 25,1 FPS; mínimo 19,1 FPS em janela de 10 s, `readback=34,49`, `present=0,14` ms/flip. O tempo bloqueado se concentra no caminho de readback; ainda não separa execução GPU anterior de transferência. Guardados log, config e prepared originais em `D:/Jogos/gabrielrecomp-playtest/evidence/baseline-4x-fit`. Alterei só `aspect=native` na instalação local para o próximo teste visual, mantendo 4× e VSync off; ainda não relançado. Se persistirem barras, distinguir ini → log `[LAUNCH] Native 16:9 enabled` → proporção da janela/captura em tela cheia; FPS deve ter A/B próprio com a mesma rota.

- Segundo playtest 2026-12-17: Johnatan confirmou widescreen no gameplay, corroborado por `[LAUNCH] Native 16:9 enabled` e `VH_ASPECT=native` em EU/AU. Em 4× com VSync off, as médias ficaram em 62–100 FPS por várias janelas antes da transição; nos últimos ~50 s, 17,4–19,9 FPS, readback 36,43–40,47 ms/flip e Present 0,13–0,14 ms. O `Map(READ)` no modo padrão pode esperar comandos GPU anteriores, então ainda não se atribui o tempo à cópia em si. Guardado log/config/manifesto em `D:/Jogos/gabrielrecomp-playtest/evidence/baseline-4x-native`. A/B preparado no mesmo pacote: única mudança `start.env.VH_READBACK=nonblocking`; o RecompLauncher releu o manifesto e exibiu `The game also gets VH_READBACK`. Sem relançar ou recompilar; comparar mesma rota/tela e medir FPS + readback + busy flips, além de artefatos. Teste unitário das políticas gráficas passou novamente. VH-012 segue aberto.

- Terceiro playtest: Johnatan localizou a queda na luta contra os esqueletos dentro da base e relatou uma travada breve na intro. No log 4×/native/VSync off com readback não bloqueante, janelas pesadas ficaram em 24–32,3 FPS; pior janela: readback 0,04 ms, Present 26,03 ms, 180 busy flips. Espera agora aparece em Present; não prova o que a GPU está executando nem ganho na mesma cena. Na intro houve um hitch de 483,6 ms (482,9 ms fora do renderer; VH-008), sem causa provada. Log/config/manifesto preservados em `D:/Jogos/gabrielrecomp-playtest/evidence/run-4x-native-nonblocking`. Alterado apenas `scale=1` na cópia local para repetir a mesma luta; mesmo hash de exe e flags, sem iniciar o jogo.

- Quarto playtest (controle 1×): Johnatan confirmou que a queda sumiu ao repetir a luta. Logs arquivados em `evidence/run-1x-native-nonblocking`; mesmo exe/manifesto, 16:9 e VSync off. Depois das primeiras três janelas, 4×: 24–32,3 FPS, Present 17,34–26,03 ms; 1×: 58,6–59,9 FPS, Present 0,13 ms. Comparação humana da mesma luta, não replay sincronizado. Escala pesa no gargalo desta cena; ainda não há correção para 4× nem identificação do trabalho exato dentro da GPU. Cópia local agora preparada em 2× (única mudança) para encontrar um meio-termo; baseline 1× preservado.

## Objetivo atual
Lançar no RecompLauncher: contrato em `recomplauncher.json` / `context/05-recomplauncher.md`.

## Launcher Hunter's Lodge e idioma (2026-12-08)
- Worktree `gabrielrecomp-launcher`, branch `feat/launcher-atmosphere`, base retail `e787a7f`. Nada foi publicado ou aplicado à instalação do RecompLauncher.
- Tema Win32 gótico original, seleção por mouse/teclado, salvar sem abrir o jogo e dois efeitos independentes, desligados por padrão. A gravação CC0 da lareira e os cues de menu são do launcher; continuam no seletor modal e durante a instalação, pausam ao mudar para outro app/minimizar e param antes da entrega ao jogo.
- Issue #3 (`Bratbatdeath`): `[game] language=es` → `VH_GAME_LANGUAGE=es` → runtime Europa/Austrália passa 5 a `XC_LANGUAGE` (direto e no bloco de opções). EUA/741 e opção padrão continuam em inglês. O valor 5 consta de `src/common/EmuEEPROM.h` no Cxbx-Reloaded. `spanishStrings.bin` e os bancos `xscn*.xib` estão no inventário local europeu; isso não comprova texto ou voz em gameplay.
- CMake/MinGW compilou o launcher, o runtime e o host europeu; `launcher/tests` (22), harness (144 executados, 1 pulado), novo teste de salvar sem jogar e probes de idioma/PCM passaram. A captura do executável real está em `logs/verification/2026-12-08-launcher-atmosphere/hunters-lodge.png`.
- Preview local sem publicar em `dist/launcher-preview/GabrielRecomp-v0.1.2-windows-x64`. Preparo europeu em `dist/launcher-preview-eu-verify` passou do zero e reutilizou o executável na segunda execução. Foram verificados os hashes do XBE e EXE e o build ID do pacote. A instalação original foi usada só como fonte de leitura.
- Revisão independente encontrou três regressões corrigidas, com testes RED→GREEN: Enter aciona o botão focado sem iniciar o jogo ao salvar; falha ao persistir preferências não bloqueia Play e mantém as opções em memória; build antigo detectado pelo ID do pacote, com Update e caminho da cópia retida preenchido. Suite da janela 22/22 e do pacote 22/22; preview recompilado e empacotado novamente.
- O usuário confirmou manualmente o funcionamento do launcher e do suporte espanhol, e gostou do som de fundo; reportou pausa ao abrir os seletores ISO/pasta e durante a barra de instalação. A causa imediata era a lógica de lifecycle do áudio; a revisão também apontou que tratar qualquer owner desabilitado como foreground manteria o som após alt-tab. Corrigido: a atividade considera o `GA_ROOTOWNER` da janela foreground e reavalia em `WM_ENTERIDLE` mais um timer de 250 ms ativo somente durante o seletor; o progresso de instalação não silencia o menu. O teste de foco modal reproduziu o caso (RED) e passou após a mudança; o teste com timer real também passou RED→GREEN em cinco repetições; o teste de instalação agora confere todos os estados registrados. Harness completo: 154 testes, 1 pulado; `launcher/tests` 22/22. Stub MinGW reconstruído e o executável da prévia atualizado, preservando `recompdata`; SHA-256 `86c60331f5d17a0aa1fb5fee1786311f350e6c92421d211dfc1b195e2c916917`. Backup anterior: `%LOCALAPPDATA%/hermes/cache/scratch/GabrielRecomp-before-modal-poll-fallback-20261208.exe`. Nenhum gameplay foi lançado por esta sessão. O usuário informa que já testou tudo e está funcionando; build e edições testados não foram especificados. O ZIP final de release ainda não foi gerado. O SAFETY STOP de isolamento de escrita permanece no harness até validação do binário exato e de todos os caminhos de armazenamento.
- Refinamento da prévia: moldura original com chanfros e rebites, couro 2x de ambientCG e brasão VH com 9 tamanhos. A síntese de lareira foi substituída por 32 s de uma gravação interna de ceich93, loop offline. Fontes CC0, transformações e hashes de entrada em `launcher/ASSET-CREDITS.txt`; efeitos de menu seguem independentes.
- Build MinGW e testes do harness (151 casos, 1 pulado), launcher (22) e verificação dos recursos PE passaram. Captura `hunters-lodge-refined.png` e amostra `hunters-lodge-fireplace.wav` sob `logs/verification/2026-12-08-launcher-atmosphere/`. O DAC/volume percebido não foi atestado por esses testes.
- Prévia no caminho original recebeu apenas o stub, documentação e ícone; mesmo runtime `0.1.2-50c3f67a56545041`. `GabrielRecomp - Atalho.lnk` preservou alvo/argumentos e passou a apontar para `HuntersLodge.ico`; releitura e `ExtractIconEx` confirmaram os dois ícones. Nada publicado, sem alterações em saves, jogo ou instalação do RecompLauncher.

## Triagem retail (2026-12-07)
- Worktree `gabrielrecomp-retail-check`, branch `fix/retail-copy-diagnostics`, base `7704056`.
- Issue #1: o SHA-256 do XBE extraído pelo jogador da edição Europa/Austrália não bate com o da build 741 aceita pela v0.1.0. Nome e tamanho informados não bastam para comprovar a identidade da ISO integral.
- `prepare.log` e `--check` passam a listar tipo, tamanhos e SHA-256, sem incluir caminhos na linha de diagnóstico. A comparação exata continua obrigatória. O manifesto deixa de sinalizar a ISO retail não testada como conhecida.
- Revisão independente: PASS, 16 testes; README do pacote orienta compartilhar só as linhas relevantes e remover caminhos pessoais, pois mensagens antigas ainda podem incluí-los.
- As duas imagens fornecidas foram auditadas. Europa/Austrália bate com Redump #19506 e com o XBE da issue #1; 56/57 arquivos gerados mudam e o global D3D passa de `0x0016BE78` para `0x0016C1F8`. O primeiro experimento apenas compilou/linkou; a integração posterior está registrada abaixo.
- XISO EUA: seções, layout e 57/57 hashes gerados iguais à build 741. O candidato local aceita o SHA-256 exato dos EUA, valida a cópia contra o hash selecionado e não mistura caches das variantes. `prepare` offline completou com código 0, os 233 arquivos extraídos bateram com a imagem e uma segunda execução reutilizou o build. A imagem menor não é o dump integral Redump #39029.
- Revisão do suporte EUA encontrou `PermissionError` bloqueando a troca de cópia se o XBE do cache não pudesse ser lido. Corrigido como cache miss, com teste RED→GREEN; 19 testes do launcher passaram e a reutilização da instalação EUA real foi reconfirmada. Alterações locais, sem commit novo ou publicação.
- Evidência local em `logs/verification/retail-editions/qualification.md`. Não anunciar gameplay ou habilitar o selo de copia retail sem qualificação. Não rodar o jogo enquanto o SAFETY STOP do harness se aplicar.

## Candidato retail v0.1.1 (2026-12-07)
- Integração local: perfil Europa/Austrália com manifesto de 57 hashes e host `main-eu-au.o` compilado pelo CMake; EUA/741 mantêm o host e os hashes comuns. Seleção exclusivamente pelo SHA-256 do `default.xbe`.
- SDK recompilado de checkout isolado de xboxrecomp `37b61d5` com `tools/patches/xboxrecomp-local.patch`; os 12 arquivos alterados conferem por SHA-256 com o checkout de referência. O ZIP do candidato foi gerado em `dist/`; manifesto embutido validado no schema oficial (0 erros).
- RC inicial: `--check` aceitou as três cópias conhecidas e rejeitou o XBE sintético (código 2); launcher 20/20 e harness 141 executados, 1 pulado. Preparo em paralelo atingiu timeout; repetição sequencial Europa/Austrália completou e EUA ficou em execução. Não entregar o RC inicial após a revisão abaixo.
- Revisão independente encontrou EXE antigo acessível após troca interrompida, `--gen` da edição errada aceito no pacote e divergência no caminho Ninja com espaços. Corrigidos: stub exige marcador e EXE; preparo remove o EXE anterior antes de modificar a cópia; empacotador fixa ambos os manifestos e lê o alvo emitido pelo Ninja. Launcher 22/22, 57 hashes da referência validados e teste real rejeitou os gerados europeus como referência sem staging. Candidato corrigido em `dist/retail-rc2`, verificação pelo ZIP em `dist/retail-rc2-installs`. Sem launch de jogo nem publicação.
- RC2 verificou preparo do zero e reutilização pelo stub empacotado em ambas as edições, em raízes independentes: `USA` (233 arquivos), `Europe-Australia` (238 arquivos). `dist/retail-rc2-installs/verification.json` registra os executáveis x64 e os hashes conferidos; SHA-256 do ZIP `9da64d3d5dd323e5fa317623e146a2bf466a7831962645f62ca1312606b571a8`. Harness corrigido: 142 testes, 1 pulado, sem falhas. Nada publicado. O SAFETY STOP permanece: falta comprovar isolamento de escrita desses binários exatos e validar menu/primeira missão em ambas as edições antes de release.
- Playtest manual: o usuário confirmou que a edição EUA abriu dentro da Área Restrita do Windows, com lentidão. Isso confirma a abertura, não desempenho nativo nem conclusão da primeira missão. Não há confirmação de gameplay Europa/Austrália. A Área Restrita é ferramenta de teste local, não dependência do instalador. O bloqueio nativo não mudou.

- O mantenedor confirmou depois que as duas builds RC2 funcionaram no teste nativo manual. Não consta validação de campanha inteira nem auditoria de isolamento nativo. Sombras ainda piscam (VH-006); cutscene do Hyde apresenta falhas e às vezes trava (VH-008). Manter ambos abertos para próximas versões; não atribuir o travamento à VH-003 sem evidência.

## Feito (verificado com execução real)
- `src/vh_launch.{c,h}`: `--game=<pasta> --data <pasta>` (também `--opt=valor`), caminhos absolutos
  obrigatórios, sem `.`/`..`, sem reparse point nas pastas criadas. Sem argumentos = comportamento original.
  `{data}\saves` → `RECOMP_SAVE_DIR`, `{data}\saves\partitions` → `RECOMP_PARTITION_ROOT`, cwd = `{data}\logs`.
- `RECOMP_PARTITION_ROOT` não absoluto → sai com código 2 antes de escrever (fail-closed).
- Erros de start: stderr sempre; MessageBox só se ninguém lê stderr e sem `RECOMPLAUNCHER`.
- Marcador `GabrielRecomp-isolated-roots-v1`; gate do harness só libera exe com ele.
- Run de 30 s em modo launcher sem tocar `%LOCALAPPDATA%\xboxrecomp`, `game\` nem a raiz do repo.
- Build clang/MinGW (llvm-mingw 20261202 em `tools/`, saída `build-llvmmingw/`): flags `-fms-extensions
  -fwrapv -fno-strict-aliasing` (TLS `__declspec(thread)` do toolkit; sem UB que o MSVC não explora) e
  alias `libxaudio2.a` → `libxaudio2_8.a` (pragma comment do toolkit). `recomp_dispatch_init` com protótipo.
- Pipeline de recomp determinístico: os 55 arquivos de `src/recomp/gen` saem idênticos byte a byte
  (`recomp_types.h` vem de `templates/runtime`).
- Release: `GabrielRecomp.exe` = stub (`src/stub/vh_stub.c`, sem código do jogo).
  `--prepare` → `runtime\python\python.exe runtime\prepare\prepare.py` (sem janela, job que morre junto);
  start → `{data}\build\GabrielRecomp-game.exe` (código 3 se ainda não construído).
- Launcher próprio (opções gráficas, escolha do usuário em 06/12): o stub sem `--game`, ou com `--options`,
  abre uma janela Win32 (Resolução 1x–4x, Wide screens fit/blur/zoom/stretch, VSync, tela cheia, Defaults,
  Data folder, Play/Quit) e grava `{data}\settings.ini` (`src/stub/vh_settings.c`, `vh_options_window.c`).
  Play do RecompLauncher (`--game/--data`) não abre janela; só aplica o ini via `VH_SCALE`/`VH_ASPECT`/
  `VH_VSYNC`/`RECOMP_FULLSCREEN`. Variáveis já definidas pelo jogador vencem; padrão não define nada
  (= original); Big Picture liga tela cheia. Data sem `--data`: `RECOMPLAUNCHER_DATA`, senão
  `<exe>\recompdata` (o `{data}` do RL). Testes: `test_settings` + `test_stub_options` (9, janela oculta,
  3/3 mutantes). Captura sem mostrar na tela: desktop Win32 separado + PrintWindow (flag 0, ~1,5 s).
- Instalação pela própria janela (minilauncher, padrão MechAssault): sem build, a janela pede o disco
  (Disc image... / Folder... / arrastar), Install roda o mesmo `prepare.py` (pipe, thread, barra de
  progresso), `wrong-input` mostra o motivo, falha aponta `logs\prepare.log`, Play liga ao terminar; fechar
  no meio pergunta antes (job mata o build). `src/stub/vh_proc.c` (aspas, comando, job). `prepare.py --check`.
  E2E real 06/12: zip limpo + ISO do usuário (arquivo local omitido) pela janela
  oculta → Ready em 322 s. README.txt/ANTIVIRUS.txt no zip.
- `launcher/prepare.py`: confere sha256 do default.xbe (VU-041), copia/extrai o disco para `{data}\game`
  (nomes inseguros pulados), roda o pipeline, confere `gen_hashes.json`, compila com o clang empacotado e
  linka com o runtime pré-compilado. `prepared.json` (build_id) é apagado antes e escrito por último;
  "Already built" se o build_id bate. Saída `progress <0..1> <texto>`; cópia errada → `wrong-input game`, código 2.
- `launcher/package.py --version X.Y.Z` → `dist/GabrielRecomp-vX.Y.Z-windows-x64.zip` (~90 MB); recusa
  empacotar .xbe/.iso/código gerado. Manifesto: `done` = `{data}/build/prepared.json`, `keeps_copy` true;
  valida no schema oficial. Deps fora do git em `tools/release-deps/` (python embed 3.14.7, capstone 5.0.7).
- E2E com env limpo (sem PATH de dev): prepare em 284 s; rerun "Already built" em 0,4 s; jogo construído
  roda 40 s e chega aos XMV da intro, com dados só em `{data}`.
- Testes: `launcher/tests` 15 OK; harness 141 OK; mutation 32/32; janela 4/4 mutantes mortos.

## Release v0.1.2 (preparo local, 2026-12-08)
- Commits locais, sem push: `a185d9a` (feat) e `975cfd2` (docs), sobre `e787a7f`, branch `feat/launcher-atmosphere`.
- ZIP gerado de `build-launcher` com gen/deps/toolchain do repo principal, por caminho explícito (`launcher/package.py`).
- Verificado offline: testzip OK; sem .xbe/.iso/código gerado; exe igual ao `GabrielRecompStub.exe` (`86c603…`); 57/57 hashes batem com os perfis 741 e Europa/Austrália; `prepare.py --check` aceita a imagem Europa/Austrália (Redump #19506, `315e87f5…`).
- ZIP final (build do commit `83f783f`): `dist/GabrielRecomp-v0.1.2-windows-x64.zip`, 95787146 bytes, SHA-256 `6f2b022b…`, build_id `0.1.2-2df7e74cbbed6c76`.
- Não feito: push, tag, DRAFT, release, comentário na issue #3. O DRAFT exige o commit no GitHub, então depende de push da branch e de OK.
- Não executado: o jogo (SAFETY STOP do harness).

## Pendente
1. Releases v0.1.0 e v0.1.1 publicadas. v0.1.1 é a Latest (07/12 23:25 UTC, alvo e787a7f).
   Falta: conta de desenvolvedor no RecompLauncher (usuário entra com GitHub no Edge dele), envio em
   recomplauncher.com/submit?platform=pc, doações: seção PayPal já no README; Ko-fi/Sponsors não feitos.
   Original Xbox: o launcher não lê `check.ids`; selo de cópia verificada só via `dumps` (Redump).
2. Confirmação visual humana da instalação pela janela e do jogo construído (E2E rodou oculto).
3. Push feito em 06/12 (main 22e1244).
4. Bugs abertos: VH-001, VH-006 (sem fix seguro), VH-008 (cutscenes: Hyde inicial e algumas in-game
   travam; HITCH 98–234 ms no lado CPU), VH-009, VH-010 (preview 3D da arma no inventário quase preto;
   print em logs/evidence/). Corrigidos sem confirmação em jogo (fix-unverified): VH-002, VH-003, VH-004. VH-003 (crash ~20 s após o Hyde) não foi verificada além desse ponto e não deve ser atribuída ao travamento do Hyde sem evidência.
5. Toolkit: resolvido; `tools/patches/xboxrecomp-local.patch` sobre 37b61d5 = árvore local byte a byte
   (inclui o commit local 0dca001, mixdown APU).

## Falha de atualização 0.1.2 no RecompLauncher (2026-12-08)
- Sintoma: a etapa de setup parava com `--data needs --game` (código 2). Com `keeps_copy` e a cópia do jogador apagada, o RecompLauncher não pede a cópia e omite todo argumento com `{input:game}` (docs: `SETUP-INPUTS.md`, `DEVELOPERS.md`). `vh_parse_args` recusava `--data` sem `--game`, também com `--prepare`. O trecho existe desde a 0.1.1 (cf31607; manifesto com keeps_copy em 8ffc9c6).
- Correção (branch `fix/prepare-keeps-copy`, a partir de `origin/feat/launcher-atmosphere`): `--prepare --data <pasta>` é aceito e a etapa usa `<data>\game` como origem. `prepare.py` trata essa pasta como cópia no lugar: `same_path` (realpath), confere o SHA e não copia nem apaga essa cópia. `--data` sozinho e `--prepare` sozinho continuam recusados.
- Testes: RED no binário real (código 2, `--data needs --game`); no parser, `launch_args_test:65` falhou antes da correção. GREEN: `launch_args_test`; `test_stub_options` (29, com o caso keeps_copy); harness completo 155 (1 pulado); `launcher/tests` 22 (6 pulados: precisam de `tools/xboxrecomp`, ausente neste worktree). `--check` somente leitura na cópia guardada do PC do mantenedor: default.xbe USA, SHA-256 13b112eb, aceito.
- Não verificado: build real no PC do mantenedor. Sem tag, ZIP ou release; `main` e `feat` não foram alterados.

## Regras
- Não editar AGENTS.md. Sem push/tag/release sem OK do usuário.
- Não commitar game/ generated/ tools/ build*/ dist/.
