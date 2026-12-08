# Reverse-Engineering & Research Index (`/research/RESEARCH.md`)

> **Rule:** Document all reverse-engineering findings for `ReSkate Studio.exe` and `reskate_cli.exe` as focused Markdown files inside `/research/`. Whenever a new research `.md` is created or updated, add or update its entry in this index. The root `CLAUDE.md` points here so the session always has a single entry point for binary findings.

---

## 1. Documentation Workflow

1. **Where findings go:** Save all binary analysis notes, format layouts, decompiler findings, and CLI command specs under `/research/` (never scatter them in the project root or `CLAUDE.md`).
2. **Keep files scoped by topic:** Use one `.md` per executable or major subsystem (e.g., `reskate-studio-internals.md`, `reskate-cli-spec.md`, `map-compiler-internals.md`, `toc-fbmod-verification.md`).
3. **Tag confidence levels:** Continue using clear markers so future implementation knows what is verified vs. inferred:
   - **`[D]`** — Verified directly in decompiler / disassembly
   - **`[S]`** — Derived from strings or RTTI only
   - **`[I]`** — Inferred from behavior or surrounding code
4. **Register every file here:** Any `.md` placed in `/research/` must be linked in the index below with a one-line summary of what it covers and its current status.
5. **Root `CLAUDE.md` pointer:** Keep a single reference to `/research/RESEARCH.md` in the root `CLAUDE.md` rather than duplicating research notes in `CLAUDE.md`.

---

## 2. Research Documents Index

| File | Target | Scope & Status |
| :--- | :--- | :--- |
| [INTERNALS.md](INTERNALS.md) | `ReSkate Studio.exe` | Baseline architecture, asset scanning, EBX/MeshSet/Cosmetic/Mod/Map pipelines, and known gaps. |
| [3D model viewer](INTERNALS.md#4-3d-mesh-viewer) | `ReSkate Studio.exe` / ModStudio | Mesh decoding, materials, viewport behavior, and a staged implementation and performance parity plan. |
| [STUDIO_BINARY.md](STUDIO_BINARY.md) | `ReSkate Studio.exe` | Installed PE identity, asset indexing, map-package validation, and patch ownership marker references. |
| `INTERFACE.md` | `ReSkate Studio.exe` | Full UI layout, navigation sidebar, top bar, 18 page screens, inspector tabs, modals, and keyboard shortcuts. |
| `CLI_SPEC.md` | `reskate_cli.exe` | Subcommands, positional args, flags, output format, and exit codes (verified from unpacked binary & runtime). |
| `[TODO: reskate-cli-spec.md]` | `reskate_cli.exe` | Subcommands, positional args, flags, stdout/stderr format, and exit codes (pending REA analysis). |
| `[TODO: map-compiler-and-gi.md]` | `ReSkate Studio.exe` | Deep decompilation of `MapCompiler::compile` and Enlighten/GI bake shader math (pending). |
| `[TODO: format-field-verification.md]` | `ReSkate Studio.exe` | Cross-check of TOC and FBMOD binary field orders against real files in `G:\skate-analysis\research\` (pending). |
