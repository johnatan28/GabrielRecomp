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

## Pré-requisitos de ambiente (a instalar)

- LLVM/Clang + Ninja (não estão no PATH ainda) — p/ XboxXBERecomp.
- MSVC: VS2022 BuildTools já instalado (cmake em `.../BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin`).
- Python 3.14 ok. Vulkan SDK 1.4.363 ok.

## Próximos passos

1. Usuário coloca o dump Xbox em `game/` (ISO redump/xiso, ou `default.xbe` + pastas).
2. Ler header do XBE: título, região, versão XDK das libs → escolher toolkit.
3. Instalar toolchain faltante, rodar `xbe_symbols` / pipeline, primeiro build, boot loop.
