# Contributing to GabrielRecomp

Thanks for wanting to hunt with us! GabrielRecomp is a static recompilation of *Van Helsing* (original Xbox), so every contribution has to follow **clean-room rules**. They protect the project; please read them before opening an issue or a pull request.

## ⚖️ Mandatory rules

1. **No game files, ever.** Do not commit, attach or link disc images, `default.xbe`, `stats.xbe`, anything from `data/` or `media/` (`*.GRP.bin`, `.xmv`, `.psh`, `.vsh`, `xbxDSP1.bin`, …), Xbox BIOS/EEPROM dumps or keys — not in commits, issues, PRs or screenshots of hex dumps.
2. **No generated code.** Everything the recompiler emits from the XBE stays in the git-ignored `generated/` folder on your machine.
3. **No leaked or proprietary SDK material.** No XDK headers, libraries or leaked source. Structures and signatures must come from public documentation, open-source projects (xemu, Cxbx-Reloaded, xboxrecomp) or your own reverse-engineering evidence.
4. **Evidence first.** When you name a function, add an override or change analysis config, cite the guest address and how you know (disassembly, runtime log, xemu comparison).

## 🗡️ What you can contribute

- Function naming / boundary evidence and analysis overrides.
- Runtime HLE for XDK calls this game uses, D3D8 render-state coverage, audio, XMV, input.
- Game-specific overrides and fixes (crashes, timing, rendering).
- Enhancements behind options (widescreen, frame rate, resolution) that keep the original behaviour as default.
- Testing reports on your hardware, docs and translations of docs.

## 🧭 Workflow

1. Open (or pick) an issue first for anything non-trivial, so work isn't duplicated.
2. Branch from `main`: `fix/<area>-<short>` or `feat/<area>-<short>`.
3. Use [Conventional Commits](https://www.conventionalcommits.org/) (`fix(kernel): …`, `feat(d3d8): …`, `docs: …`).
4. Keep a PR to one subsystem or one bug. Fill in the PR template, including how you tested.
5. Before pushing, `git status` must show **nothing** under `game/`, `generated/`, `tools/` or build folders.

## 🐞 Reporting bugs

Use the **Bug report** form. Always include: your dump type (Redump ISO / XISO / extracted folder), Windows version, GPU, the build/commit you ran, and the log. Never attach game files.

## 💬 Conduct

This project follows the [Contributor Covenant](./CODE_OF_CONDUCT.md). Be kind; we're all here because we like the game.
