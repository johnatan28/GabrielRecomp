# MEMORIA — vanhelsing-recomp (GabrielRecomp)

Estado por marcos. Sem segredos. Atualizar a cada marco e antes de encerrar.

## Objetivo atual
Lançar no RecompLauncher: contrato em `recomplauncher.json` / `context/05-recomplauncher.md`.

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
  3/3 mutantes). Captura sem mostrar na tela: desktop Win32 separado + PrintWindow.
- `launcher/prepare.py`: confere sha256 do default.xbe (VU-041), copia/extrai o disco para `{data}\game`
  (nomes inseguros pulados), roda o pipeline, confere `gen_hashes.json`, compila com o clang empacotado e
  linka com o runtime pré-compilado. `prepared.json` (build_id) é apagado antes e escrito por último;
  "Already built" se o build_id bate. Saída `progress <0..1> <texto>`; cópia errada → `wrong-input game`, código 2.
- `launcher/package.py --version X.Y.Z` → `dist/GabrielRecomp-vX.Y.Z-windows-x64.zip` (~90 MB); recusa
  empacotar .xbe/.iso/código gerado. Manifesto: `done` = `{data}/build/prepared.json`, `keeps_copy` true;
  valida no schema oficial. Deps fora do git em `tools/release-deps/` (python embed 3.14.7, capstone 5.0.7).
- E2E com env limpo (sem PATH de dev): prepare em 284 s; rerun "Already built" em 0,4 s; jogo construído
  roda 40 s e chega aos XMV da intro, com dados só em `{data}`.
- Testes: `launcher/tests` 12 OK; harness 125 OK; mutation 32/32.

## Pendente
1. Testar o prepare com a .iso real (testados: pasta extraída e XISO sintética).
2. Confirmação visual humana do jogo construído pelo prepare (o E2E rodou com janela oculta).
3. Release/tag/push: só com OK do usuário. Repo do manifesto: `johnatan28/GabrielRecomp`.
4. Bugs abertos: VH-001, VH-006 (sem fix seguro), VH-008 (cutscenes: Hyde inicial e algumas in-game
   travam; HITCH 98–234 ms no lado CPU), VH-009, VH-010 (preview 3D da arma no inventário quase preto;
   print em logs/evidence/).
5. Toolkit `tools/xboxrecomp` com 10 arquivos modificados fora do pin (0dca001 vs 37b61d5): versionar
   (fork ou tools/patches/) antes do release.
6. Confirmação visual humana da janela de opções.

## Regras
- Não editar AGENTS.md. Sem push/tag/release sem OK do usuário.
- Não commitar game/ generated/ tools/ build*/ dist/.
