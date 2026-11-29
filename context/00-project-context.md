# Van Helsing (2004) — Static Recomp — Contexto do projeto

Iniciado em 2026-11-29. Projeto irmão de `ghostrider-recomp` (PS2), rodando em paralelo.

## Decisão de plataforma: Xbox original (não PS2)

O jogo (Saffire / Vivendi, mai/2004) saiu em PS2, Xbox e GBA. Escolhemos a versão **Xbox**:

- Versão Xbox é tecnicamente superior (resolução/framerate/texturas) à de PS2.
- CPU do Xbox é x86 (Pentium III) + D3D8: o recomp traduz x86 → C/C++ e reimplementa
  kernel/XDK no nível de API. Não há VU0/VU1/GS/IOP pra emular — o que no Ghost Rider (PS2)
  é a maior fonte de bugs e lentidão.
- Já existem toolkits maduros de recomp de Xbox original com vários jogos portados.

Fallback: PS2 via PS2Recomp (mesma stack do Ghost Rider) ou `ps2-native-recomp` (exoteric33).
Seriais PS2: SLUS-20738 (NTSC-U), SLES-51908 (PAL), SLPM-65723 (JP).

## Estado da arte (pesquisa 2026-11-29)

- **Nenhum recomp de Van Helsing existe** (nem Xbox nem PS2).
- `Cwf1997/vanhelsing` — "decomp" Xbox, só um esqueleto (2 commits, dez/2025). Valor quase nulo,
  mas checar depois se tem algum símbolo/estrutura útil.

## Toolkits candidatos (clonados em `tools/`, git-ignored)

| Toolkit | Pontos | Ports feitos |
|---|---|---|
| `TGP482/XboxXBERecomp` (MIT) | x86→C++, D3D12/D3D11/Vulkan, XAudio2, SDL3, template de jogo, `xbe_symbols` gera config automática via assinaturas XDK, overrides `X86_FUNC`, Bink fix. Build: Clang + Ninja. **XDKs suportados: 4831, 5659, 5849.** | Splinter Cell DA, BLACK, 007 FRWL, 007 Nightfire, Red Dead Revolver |
| `sp00nznet/xboxrecomp` (MIT) | Pipeline Python (xbe_parser→disasm→func_id→abi→recomp), x86→C, D3D8→D3D11 / GL, NV2A, deriva layout do próprio XBE. Build: MSVC. Comunidade maior. | Burnout 3, SSX 3, Gladius, etc. |

**Escolha pendente** até termos o `default.xbe`: depende da versão do XDK linkada no jogo.
Se for 4831/5659/5849 → XboxXBERecomp é o caminho mais curto. Senão, xboxrecomp (ou gerar
assinaturas novas pro XBERecomp).

## Regras clean-room (iguais ao Ghost Rider)

- Nunca commitar arquivos do jogo (ISO, `default.xbe`, `data/`, BIOS), código gerado, nem builds.
- Dump vem do disco do próprio usuário. Não baixar ISO da internet.

## Dump em uso (2026-11-29) — `game/` (cópia de `Downloads\Van Helsing`)

- Pasta extraída: `default.xbe` (2.314.240 B, md5 `07d8ee885d89f02734fdf1a960128743`), `stats.xbe`,
  `data/`, `media/` — 231 arquivos, 2,3 GB. Nomes `*.GRP.bin` são os nomes reais (o XBE referencia `.GRP.BIN`).
- XBE: título "Van Helsing", Title ID `56550029` (**VU-041**, mesmo serial do retail no redump #19506),
  região 0x7 (mundial, igual ao disco retail único), cert ver 1, build 2004-03-16 02:17 UTC,
  pdb `c:\van\src\build\xbx\release\van.exe`, entry 0x000F9F6F, base 0x10000.
- **XDK 5788** em todas as libs (XAPILIB, D3D8, XBOXKRNL, LIBCMT, XMV, D3DX8, XGRAPHC, DSOUND) — release, não debug.
- Seções: .text@11000+13A14C, D3D, XMV, D3DX, XGRPH, DSOUND, XPP, .rdata, .data, DOLBY, $$XTIMAGE, $$XSIMAGE, .XTLID.
- Vídeos XMV (14), sem Bink. Áudio XACT (.xwb/.xsb) no stats.xbe.
- Sobras de build interno: `make.bat` (`gdfutil . vh_xbx_03152004_741.iso`) e `data/watermark.ini`
  (marca d'água "Saffire Internal", `current=none`). Provavelmente build final/candidato a gold (build 741, 15/03/2004);
  não confirmado contra hash do XBE retail.

## Toolkit escolhido: `sp00nznet/xboxrecomp`

XboxXBERecomp só tem assinaturas pra XDK 4831/5849 (5659 só layout) — **5788 não suportado**.
xboxrecomp é title-agnostic e usa MSVC (já instalado). Rodado com sucesso:
- `tools.xbe_parser` → `game/default_analysis.json` (nome tem que ser `<stem>_analysis.json`).
- `tools.disasm --text-only` (107 s) → ~12,4k funções na .text.
- `tools.func_id` → 4.642 game classificadas, 7.799 unknown, 365 xdk_caller, 12 CRT.
- Pendente: chamadas para seções XDK não varridas (D3D ~138, DSOUND ~50, XPP 13, XMV 10, XGRPH 8, D3DX 4) —
  decidir `--extra-sections` vs HLE pelo runtime. Depois: `tools.abi_analysis` (obrigatório) → `tools.recomp`.

## Pré-requisitos de ambiente (a instalar)

- LLVM/Clang + Ninja (não estão no PATH ainda) — p/ XboxXBERecomp.
- MSVC: VS2022 BuildTools já instalado (cmake em `.../BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin`).
- Python 3.14 ok. Vulkan SDK 1.4.363 ok.

## Próximos passos

1. Usuário coloca o dump Xbox em `game/` (ISO redump/xiso, ou `default.xbe` + pastas).
2. Ler header do XBE: título, região, versão XDK das libs → escolher toolkit.
3. Instalar toolchain faltante, rodar `xbe_symbols` / pipeline, primeiro build, boot loop.
