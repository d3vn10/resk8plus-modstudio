# Installed ReSkate Studio executable

December 6, 2026. Target: `D:/Applications/ReSkate Studio/ReSkate Studio.exe`. REA identified a 9,350,656-byte AMD64 PE32+ file with SHA-256 `5de39075492cfe41d2bdc3ff7fe8b2cb4bb085830f0a2d691875450074378d86`. Addresses below use the preferred PE image base `0x140000000`. The file has readable application code and strings. Its digest differs from the packed artifact in [INTERNALS.md](INTERNALS.md). The layout reader lines up with the earlier dump at RVA `0x1d8f00`, which establishes correspondence for that function.

## Main workflows

| Workflow | Evidence |
| --- | --- |
| Connect and index assets | [D] The routine at `0x1400c6370` references the worker-queue error, the unsaved-project reconnect guard, and both `asset-index.bin` and `asset-types.bin`. The layout reader at `0x1401d8f00` references `Patch` and two `layout.toc` paths. |
| Preview and inspect | The REA import table declares D3D11, D3D12, DXGI, D3DCompiler, and Media Foundation dependencies. The previous [internals analysis](INTERNALS.md) maps the indexed asset selection through EBX decode to texture, mesh, audio, and video inspectors. |
| Build cosmetics and mods | [S] The installed file contains `RSPROJT1`. The prior decompiler pass traces cosmetic creation from a donor through asset edits, project serialization, and FBMOD export. |
| Import and validate a map | [D] The progress parser at `0x14001c510` references `RESKATE_MAP_PROGRESS=` and the `message`, `total`, and `current` fields. The package reader at `0x140283840` references `map.json` and diagnostics for unsupported format, non-Y-up coordinates, unordered shadow streaming distances, unknown material or surface references, shared geometry outside prototype space, empty buildable geometry, and malformed reflection-probe transforms. |
| Mark patch and staging ownership | [D] Routines at `0x1403e84d0` and `0x1403e8b80` reference `.reskate-studio-patch`. The latter contains patch-build-identity write errors. Routines at `0x1404aba40` and `0x1404acea0` reference `.reskate-studio-staging`. The latter contains staging-marker creation and write errors. |

## Additional checks from REA/IDA pseudocode

- [D] The layout reader parses the base layout before considering the patch layout. On the optional patch path, it checks filesystem status and reparse metadata before parsing and merging the second layout.
- [D] The manifest merge at `0x1401d8040` enables persistent catalog mode when either `layeredInstallChunkFiles` or `unlayeredInstallChunkFiles` is present across the loaded manifests. It reads `persistentIndex` separately. The TOC reader at `0x1401a93a0` selects four 32-bit words per chunk location in persistent mode and three in compact mode. The CAS identifier decoder at `0x1401acbd0` reads an 8-byte persistent ID or a 4-byte compact ID, followed by the reader's offset and size fields. This was checked against local IDA output for the PE digest above. No shipped compact manifest was present in the local sample.
- [D] The map progress parser looks up the `progress` field alongside `message`, `total`, and `current`.
- [D] The patch and staging readers check the marker contents. The decompiler shows `ReSkate Studio native Patch v1\n` and `ReSkate Studio staging v1\n` in the respective comparisons.

REA PE import evidence: `ev_40f60baf56d15cbd7a1bee20b21d29afeeeeae49a00f10d464e24bcdf20870ff`. REA/IDA decompilation of four routines: `ev_bc79cfeb59bf1231570cd120a9590d5e3f9b31301474c39f319f2996436d0181`. Function references were cross-checked with x64 disassembly bounded by the PE unwind table. This pass examined static behavior. End-to-end map compilation and deployment, including the GI bake and rollback paths, still need verification.
