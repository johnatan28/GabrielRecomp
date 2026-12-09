# MEMORIA — vanhelsing-recomp (GabrielRecomp)

Estado por marcos. Sem segredos. Atualizar a cada marco e antes de encerrar.

## Objetivo atual
Lançar no RecompLauncher: contrato em `recomplauncher.json` / `context/05-recomplauncher.md`.

## Launcher Hunter's Lodge e idioma (2026-12-08)
- Worktree `gabrielrecomp-launcher`, branch `feat/launcher-atmosphere`, base retail `e787a7f`. Nada foi publicado ou aplicado à instalação do RecompLauncher.
- Tema Win32 gótico original, seleção por mouse/teclado, salvar sem abrir o jogo e dois efeitos independentes, desligados por padrão. A gravação CC0 da lareira e os cues de menu são do launcher; continuam no seletor modal e durante a instalação, pausam ao mudar para outro app/minimizar e param antes da entrega ao jogo.
- Issue #3 (`Bratbatdeath`): `[game] language=es` → `VH_GAME_LANGUAGE=es` → runtime Europa/Austrália passa 5 a `XC_LANGUAGE` (direto e no bloco de opções). EUA/741 e opção padrão continuam em inglês. O valor 5 consta de `src/common/EmuEEPROM.h` no Cxbx-Reloaded. `spanishStrings.bin` e os bancos `xscn*.xib` estão no inventário local europeu; isso não comprova texto ou voz em gameplay.
- CMake/MinGW compilou o launcher, o runtime e o host europeu; `launcher/tests` (22), harness (144 executados, 1 pulado), novo teste de salvar sem jogar e probes de idioma/PCM passaram. A captura do executável real está em `logs/verification/2026-12-08-launcher-atmosphere/hunters-lodge.png`.
- Preview local sem publicar em `dist/launcher-preview/GabrielRecomp-v0.1.2-windows-x64`. Preparo europeu em `dist/launcher-preview-eu-verify` passou do zero e reutilizou o executável na segunda execução. Foram verificados os hashes do XBE e EXE e o build ID do pacote. A instalação original foi usada só como fonte de leitura.
- Revisão independente encontrou três regressões corrigidas, com testes RED→GREEN: Enter aciona o botão focado sem iniciar o jogo ao salvar; falha ao persistir preferências não bloqueia Play e mantém as opções em memória; build antigo detectado pelo ID do pacote, com Update e caminho da cópia retida preenchido. Suite da janela 22/22 e do pacote 22/22; preview recompilado e empacotado novamente.
- O usuário confirmou manualmente o funcionamento do launcher e do suporte espanhol, e gostou do som de fundo; reportou pausa ao abrir os seletores ISO/pasta e durante a barra de instalação. A causa imediata era a lógica de lifecycle do áudio; a revisão também apontou que tratar qualquer owner desabilitado como foreground manteria o som após alt-tab. Corrigido: a atividade considera o `GA_ROOTOWNER` da janela foreground e reavalia em `WM_ENTERIDLE` mais um timer de 250 ms ativo somente durante o seletor; o progresso de instalação não silencia o menu. O teste de foco modal reproduziu o caso (RED) e passou após a mudança; o teste com timer real também passou RED→GREEN em cinco repetições; o teste de instalação agora confere todos os estados registrados. Harness completo: 154 testes, 1 pulado; `launcher/tests` 22/22. Stub MinGW reconstruído e o executável da prévia atualizado, preservando `recompdata`; SHA-256 `86c60331f5d17a0aa1fb5fee1786311f350e6c92421d211dfc1b195e2c916917`. Backup anterior: `C:/Users/Johnatan/AppData/Local/hermes/cache/scratch/GabrielRecomp-before-modal-poll-fallback-20261208.exe`. Nenhum gameplay foi lançado por esta sessão. O usuário informa que já testou tudo e está funcionando; build e edições testados não foram especificados. O ZIP final de release ainda não foi gerado. O SAFETY STOP de isolamento de escrita permanece no harness até validação do binário exato e de todos os caminhos de armazenamento.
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
