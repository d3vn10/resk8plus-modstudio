# ReSkate Studio (C++ Clone) — Project Outline & Claude Session Guide

> **Objective:** Build a clean-room, modern C++ project that compiles into a single Windows `.exe` capable of performing every function of `ReSkate Studio.exe` and `reskate_cli.exe`, with unified GUI and terminal CLI modes plus targeted quality-of-life improvements.

---

## 1. Reference Pointers & Pending Inputs

- **Technical Reference:** `research\INTERNALS.md` (architecture, binary formats, and subsystem behavior).
- **UI Layout Specification:** `[TODO: Analyze ReSkate Studio.exe interface and GUI into research\UI_SPEC.md]` — No structural modifications to the UI layout are expected; implement directly against that specification when provided.
- **CLI Specification:** `[TODO: Analyze reskate_cli.exe]` — All commands, flags, and behaviors from `reskate_cli.exe` will be integrated into the main `.exe` so it can be invoked directly from a terminal with full command parity.

---

## 2. Core Engineering Principles (Read Before Writing Code)

### A. Understand Intent — Do Not Blindly Byte-Match

- This project is a **functional clone**, not a byte-matching decompilation. Never throw code together just to mirror decompiled assembly or match binary output byte-for-byte.
- For every subsystem, first understand **why** the original executable does what it does (data flow, invariants, Frostbite format constraints), then implement that behavior cleanly using proper modern C++ practices:
  - Clear module boundaries, RAII resource management, strong types, explicit error propagation (`std::expected` / status objects), and deterministic async task lifecycles.
  - Keep GUI, CLI, rendering, and core Frostbite/modding logic decoupled so both the UI and terminal commands drive the exact same underlying engine.

### B. Pragmatic Validation — Rethink SHA-256 Gates

- Historically, strict SHA-256 whitelists against the game executable and donor assets were used as a catch-all to stop crashes caused by bad mod-creator techniques. That is no longer necessary.
- **Policy for this codebase:**
  - **Configuration only:** Use SHA-256 / build fingerprinting only to identify which game configuration or layout ruleset to apply for compatibility (e.g., persistent-catalog vs. legacy compact-catalog layout, or selecting the matching shader/offset profile).
  - **Never block data loading on a hash mismatch:** Do not reject or throw away data just because a SHA-256 check fails. If the user's data is valid, blocking it prevents the only thing the user opened the tool to do. If the data is genuinely malformed, structural/bounds parsing will fail naturally—handling bad data is not a reason to gatekeep good data.
  - **Evaluate every check critically:** Before implementing any guard from the original binary, ask *"What does this check actually stop if it fails?"* Keep structural bounds checks, cycle guards, and transactional deployment safety (mutexes, rollback receipts, leaving unmanaged `Patch/` folders untouched). Drop arbitrary hash-pinning that blocks valid workflows.

### C. Quiet, High-Value UX Improvements

- While cloning the full feature set, continuously look for ways to reduce friction for the end user **without** breaking the natural flow of the application.
- **Example — Direct Donor Selection:** Currently, cosmetics can only be created from the Cosmetics tab. When a cosmetic-compatible asset node is focused in the **Assets** tab, add a right-click context menu option: **"Use this as a donor"**, routing that asset directly into the cosmetic creation flow.
- **UX Guardrails (What to Avoid):**
  - No intrusive modal popups or confirmation walls.
  - No walls of explanatory text in the UI.
  - No duplicate buttons or multiple menu paths that all perform the exact same action.
  - Every addition should feel native, quiet, and immediately useful.

---

## 3. Target Architecture Map

All source code for the executable should be contained within `src\`, and use `Ninja` for building. Organize the C++ codebase into four decoupled layers mirroring the original domain boundaries:

1. **`reskate::core` (Infrastructure & Async)**
   - Thread pool / task runner for background operations (scanning, decoding, texture/mesh conversion, map compilation, patch deployment) with UI-thread completion callbacks and progress reporting.
   - Logging, configuration, cache management (`%LOCALAPPDATA%\ReSkateStudio\Cache\`), and CLI argument dispatcher.
2. **`reskate::sdk` (Frostbite Engine Access)**
   - `FrostbiteAssetManager`, `AssetDatabase`, `NativeAsset`, `io::Guid`.
   - `layout.toc` DbObject reader (persistent-catalog and legacy compact-catalog, symlink/junction detection).
   - Binary TOC reader (`0x01CED100` / `0x03CED100`), Superbundle & bundle-region readers, CAS block decompressor (raw, zlib, LZ4, Zstd + dictionary, Oodle via game DLL).
   - EBX RIFF parser (`EBXD`, `EFIX`, `EBXX`, `REFL`, `RFL2`) preserving raw boxed values for undecodable fields.
   - `MeshSet`, `LoadedTexture`, `TextureCache`, InitFS (AES).
3. **`reskate::modding` (Creation, Compilation & Deployment)**
   - `cosmetics`: `CosmeticService`, `CosmeticCatalog`, `create_cosmetic` (item cloning, `ReSkateMat1_…` aliases, bundle-ref table injection, DXTex BC7/BC3 encoding, slot hiding, VFX/effects).
   - `projects` & `mods`: `.fbproject` (`RSPROJT1` v1–2 + legacy `FROSTY` import), FBMOD export (`FROSTY\0\x01` v1–6), `ModCompiler` / `ModPlan` / `ConflictChoice` (load order, auto-merge, blocked overlaps).
   - `maps`: `MapCompiler` (headless Blender `.blend`/`.fbx` import, `map.json` validation, texture/material/LOD authoring, WorldPartition cells, Enlighten/GI probe baking, native Patch packaging).
   - `deploy`: `PatchDeployer` (transactional staging `.reskate-studio-staging`, mutex, link/junction guard, `.reskate-studio-patch`, `.ReSkateStudio-last-deploy.db` receipt, `Mods/<name>`, undo/restore).
   - Supporting modules: `models`, `textures`, `materials::native`, `blueprints`, `scripts`, `media`, `initfs`, `exporting`.
4. **`reskate::studio` (GUI, Scene & DX12 Viewport)**
   - `ui::Workspace` (main window, asset tree, filter/search, right-hand inspector dispatch, Cosmetics/Mods/Maps tabs, context menus).
   - `render`: `Dx12ModelPreview`, `Dx12TexturePreview`, `MaterialTextureResolver`, `NativePreviewProgram/Material`, `CosmeticMannequin`, `ShaderUsageIndex` (original game shader bytecode path + compatibility HLSL path).
   - `scene::SceneEditor`, `blender` bridge, `video` (WebM), audio (`vgmstream`).

---

## 4. Overall Project Roadmap & Progress Branches

Use this checklist to track implementation. Major milestones branch into independent workstreams so progress toward the finished `.exe` stays measurable.

### Phase 1: Project Foundation & Unified Entry

- [ ] Set up CMake / MSVC C++20+ build system and third-party dependencies (zlib, lz4, zstd, DirectX 12, DXTex, vgmstream, WebM, JSON).
- [ ] **Branch 1A — Unified Entry Point:** Build `main` / `WinMain` dispatch so launching with no arguments starts the GUI and launching from a terminal routes into the CLI handler.
- [ ] **Branch 1B — Core Async & Cache:** Implement worker-thread task queue, cancellation/progress hooks, and local cache directory management.

### Phase 2: Frostbite SDK & Asset Indexing

- [ ] **Branch 2A — Build Config Detection:** Implement non-blocking game-build fingerprinting (SHA-256 used strictly to select compatibility config/layout profile, never to abort valid data).
- [ ] **Branch 2B — Layout & Binary TOC:** Parse `Data/layout.toc` and optional `Patch/layout.toc` (both persistent and legacy compact catalogs) + binary superbundle TOCs (`0x01CED100` / `0x03CED100`).
- [ ] **Branch 2C — Bundles & CAS Decompression:** Implement bundle-region readers and block-compressed CAS extraction (raw, zlib, LZ4, Zstd, Oodle DLL) + InitFS AES handling.
- [ ] **Branch 2D — Flat Asset Database & Secondary Indexes:** Build the 280-byte record table (`EBX`/`RES`/`Chunk`), `asset-index.bin` / `asset-types.bin` caching, and secondary indexes (levels, scripts, shader usage, cosmetics, media).

### Phase 3: EBX Decoding, Blueprints & Asset Inspectors

- [ ] **Branch 3A — EBX RIFF Parser:** Decode `EBXD`/`EFIX`/`EBXX`/`REFL`/`RFL2` with raw fallback for undecodable boxed values and project-edit overlay support.
- [ ] **Branch 3B — Asset Tree & Filtering:** Implement `/` path splitting, `*type` search prefix, type filter, "Edited only", and folder counts.
- [ ] **Branch 3C — Panel Dispatch & Media Inspectors:**
  - [ ] Texture preview + import/export.
  - [ ] MovieTexture2Asset WebM player.
  - [ ] NewWave/LocalizedWave audio playback (`vgmstream`).
  - [ ] LuaAsset source viewer & ClipControllerAsset animation inspector.
  - [ ] Generic PROPERTIES table (Export raw / Import EBX / Revert).
- [ ] **Branch 3D — Blueprint Graph View:** Render nodes from blueprint objects and edges from `EventConnections` / `PropertyConnections` / `LinkConnections`, with search, "Connections only", and double-click child navigation.

### Phase 4: 3D Mesh Viewer & DX12 Renderer

- [ ] **Branch 4A — MeshSet Decoder:** Parse Rigid/Skinned/Composite meshes (current + legacy layouts), vertex streams (UV0 Half2/Float2/Half4, UV1, color, weights), and triangle-list sections.
- [ ] **Branch 4B — Material & Shader Resolution:** Resolve `ShaderBlockDepot` rows and authored/fallback (`neutral_packed`) textures.
- [ ] **Branch 4C — Dual DX12 Shading Paths:**
  - [ ] Original game shader path (shipped bytecode in DX12 with native lighting).
  - [ ] Compatibility HLSL shader path (material/opacity textures + UDIM arrays).
- [ ] **Branch 4D — Viewer Controls:** LODs, sections, skeleton, body shapes/deformation, animation playback, `CosmeticMannequin`, stock skateboard, and sticker positions.

### Phase 5: Cosmetic Pipeline & Workflow Enhancements

- [ ] **Branch 5A — Cosmetic Scanner:** Scan `items/` (`own_*`) and `DelMarItemTypeAsset` categories (plus special-cased boards, trucks, stickers, player cards, skin tones); cache in `cosmetics.bin`.
- [ ] **Branch 5B — Dependency & Visibility Resolution:** Resolve `AssetPaths[]`, `AppearanceShaderExpressionPreset`, cycle-safe geometry chains, `DingoCustomizationSlot` / `DingoSlotHidingDefinitionAsset`, `DelMarItemCollectionAsset`, `*_cas_main_bundlereftable`, VFX, and gameplay effects.
- [ ] **Branch 5C — Cosmetic Creation (`create_cosmetic`):** Clone item partition with new `HashedAssetKey`, generate `ReSkateMat1_…` aliases, update bundle-ref tables and collections, convert PNG/DDS to BC7/BC3 via DXTex (matching dimensions/mips/array layout), and support shader donor swaps.
- [ ] **Branch 5D — UX Enhancement ("Use this as a donor"):** Detect cosmetic-compatible asset nodes in the Assets tab and add the right-click **"Use this as a donor"** action to seed the Cosmetics workflow directly.

### Phase 6: Projects, FBMODs, Mod Merging & Patch Deployment

- [ ] **Branch 6A — Project Serialization:** Read/write `.fbproject` (`RSPROJT1` v1–2) and convert legacy `FROSTY` projects on open.
- [ ] **Branch 6B — FBMOD Export:** Refresh native assets, resolve non-colliding custom shader aliases, and write Frosty-compatible FBMOD (`FROSTY\0\x01` v1–6) with CAS-compressed payloads.
- [ ] **Branch 6C — Multi-Mod Compiler (`ModCompiler`):** Load-order management, resource conflict table (Auto merge / Identical / Selected mod / Load order / Blocked), automatic cosmetic/bundle merging, and native `Patch/` generation (CAS `1–255`, binary bundles, perfect-hash TOC, `layout.toc`, `initfs_win32`).
- [ ] **Branch 6D — Transactional Deploy & Undo:** Staging marker, single-deploy mutex, symlink/junction checks, `.reskate-studio-patch` + `.ReSkateStudio-last-deploy.db` receipt, `Mods/<name>` install, and clean restore.

### Phase 7: 3D Scene to Map Compiler

- [ ] **Branch 7A — Blender Bridge:** Headless Blender execution on `.blend` / `.fbx` outputting `map.json`, GLBs, assets, and `RESKATE_MAP_PROGRESS=` streaming.
- [ ] **Branch 7B — Schema Validation:** Validate `map.json` (materials, collision shapes, lights, audio, interaction prefabs, 16-bit NPC route limits, loading screen/logo).
- [ ] **Branch 7C — Map Compiler (`MapCompiler`):** Resolve `bam_levelroot` / `dingolevel_root`, author material blocks & LOD groups, build render/collision objects, WorldPartition cells, vista proxies, level graph, GI/Enlighten probe bake, gameplay entities, and persistent-catalog native `Patch` packaging.

### Phase 8: CLI Analysis & Integration

- [ ] **Branch 8A — Reverse-Engineer `reskate_cli.exe`:** Document all subcommands, positional arguments, flags, stdout/stderr formatting, and exit codes.
- [ ] **Branch 8B — Engine Binding:** Wire every CLI command into the shared `reskate::sdk` / `reskate::modding` APIs inside the main `.exe` with automated CLI regression tests.

### Phase 9: UI Integration & Final Polish

- [ ] **Branch 9A — UI Implementation:** Build `ui::Workspace` against the upcoming UI layout specification.
- [ ] **Branch 9B — UX & Flow Audit:** Verify zero intrusive dialogs, zero duplicate controls, and smooth cross-tab workflows (including right-click donor routing).
- [ ] **Branch 9C — End-to-End Verification:** Test against real `.toc`/`.sb`/`.cas`/`.fbmod`/`.fbproject` files and live game deployment/undo cycles.

---

## 5. Known Gaps to Resolve During Development

- `reskate_cli.exe` has not been analyzed yet (command surface and exit codes TBD).
- UI layout specification has not been provided yet (to be linked in Section 1).
- `MapCompiler` internals and GI/Enlighten bake shader math were only inferred from strings in the initial analysis and will require deeper inspection during Phase 7.
- Exact binary field orders for TOC and FBMOD headers came from a single decompiler pass and should be cross-checked against real game/mod files during Phases 2 and 6.