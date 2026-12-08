# ReSkate Studio internals

Dec 6, 2026 · @d3vn

Target: `D:\Applications\ReSkate Studio\ReSkate Studio.exe` (sha256 fa0b4843…0a10). UPX-packed, so the code was read from a memory dump of the running process (image base 0x7FF71D890000). Analysed with REA backed by IDA. Addresses are in the dump and only valid for this build.

Tags: **\[D\]** read in decompiler, **\[S\]** taken from strings or RTTI only, **\[I\]** inferred.

## 0. Architecture map \[S\]

- `reskate::sdk`: game access. `assets::FrostbiteAssetManager`, `AssetDatabase`, `NativeAsset`; `ebx::Document/Object/Value/Reference`; `resources::MeshSet`, `LoadedTexture`, `TextureCache`; `io::Guid`.
- `reskate::modding`: `cosmetics` (CosmeticService, CosmeticCatalog, create\_cosmetic…), `models`, `maps` (MapCompiler plus collision/lighting/traffic/audio/ebx), `mods` (ModCompiler, ModPlan, ConflictChoice), `projects`, `deploy` (PatchDeployer), `textures`, `materials::native`, `blueprints`, `scripts`, `media`, `initfs`, `exporting`.
- `reskate::studio`: `ui::Workspace` (the whole UI), `scene::SceneEditor`, `render::Dx12ModelPreview`, `Dx12TexturePreview`, `MaterialTextureResolver`, `NativePreviewProgram/Material`, `CosmeticMannequin`, `ShaderUsageIndex`, `blender`, `video`.
- `reskate::core::async`: every long operation is `Workspace::start_X`. It posts lambda\_1 (worker) and lambda\_2 (UI completion). Scans, decoding, map builds and deploys run off the UI thread; DX12 uploads go back to the render thread.
- I resolved 206 task lambdas to their code bodies (RTTI → COL → vtable → `_Do_call`). The list is in `scratchpad/lambdas2.tsv`.

## 1. Scanning the Data folder and TOC files

Entry: `FrostbiteAssetManager::load` = `sub_7FF71DA37FA0` \[D\]. Steps:

1. **Build gate.** Hashes 15 "native input files" (Skate.exe is special-cased) and compares path, size and SHA-256 against a manifest. The manifest is embedded AES-GCM-encrypted with an XOR-obfuscated key (`sub_7FF71DA64140`). Any mismatch throws `UnsupportedBuild`. So Studio supports exactly one game build per release.
2. **Layout.** `sub_7FF71DA68F00` reads `Data/layout.toc`, then optionally `Patch/layout.toc`. It also detects a symlinked or junction Patch folder. The file is decoded as a DbObject, then fields are read: `superBundles`, `installManifest`, `installChunks`, `layeredInstallChunkFiles`, `unlayeredInstallChunkFiles`. Studio handles both the current persistent-catalog layout and the legacy compact-catalog layout.
3. **Cache.** Studio builds a key from the `.toc/.sb/.cas` files under Data and Patch/Win32, then tries `%LOCALAPPDATA%\ReSkateStudio\Cache\asset-index.bin`.
4. **Binary TOC per superbundle** (`sub_7FF71DA393A0`, when there's no cache):
   - magic `0x01CED100` or `0x03CED100`, plus a 556-byte signature header
   - header u32s: bundle table, bundle count, chunk hash map, chunk GUIDs, chunk count, chunk data, string table, flags
   - bundle entry: name offset, size (low 30 bits; bit 30 = inline in `.sb`), offset
   - chunk entry: GUID + location (CAS file id → `cas_NN.cas`, offset, size)
5. **Bundles:** binary superbundle and bundle-region readers (`sub_7FF71DA3B900`, `sub_7FF71DA7AAE0`, `sub_7FF71DA7B230`): string table, EBX/RES/chunk lists, 16-byte RES metadata.
6. **CAS:** block-compressed, ≤64 KiB blocks: raw, zlib, LZ4, Zstd with dictionary, Oodle (uses the game's own DLL).
7. **Asset types:** every EBX header is read for its type (`asset-types.bin`). Then the index cache is saved.

Result: one flat table of 280-byte records (kind 0 = EBX, 1 = RES, 2 = Chunk; name, type, chunk GUID, res type). Every feature reads it through `sub_7FF71DA3B6B0`, which checks the decoded size against native metadata. Extra indexes are built on top: levels, scripts, shader→material→mesh usage, cosmetics, media, and InitFS (AES key found in Skate.exe).

The head 625200 base InitFS uses a `0x22c`-byte native envelope followed by a DbObject with an `encrypted` blob. AES-128-CBC with PKCS#7 padding yields a DbObject list of `$file` records containing `name` and `payload`. The reference CLI reports 134 files and 732,884 payload bytes. The inspected file list contains scripts, configuration, and `stripped_database.dbmanifest`. It has no shared EBX descriptor entry.

On head 625200, the reference CLI's `find-name` returned zero matches for each of `SharedTypeDescriptor`, `TypeInfo`, and `stripped_database`. The installed tree also had no loose file with `SharedTypeDescriptor` or `TypeInfo` in its name. The adjacent Studio Plus source's RIFF document reader requires exactly one embedded `REFL` or `RFL2` chunk. These checks cover the reported asset names, loose filenames, and that reader. A catalog with a different name or a table inside an archive, resource, or executable remains possible.

A codec-enabled diagnostic build scanned all 185,301 indexed base EBX assets on head 625200 after the REFL name fix. It resolved 140,263 roots. Another 29,888 assets passed RIFF EBX inspection and had embedded reflection, but root lookup rejected their unequal EFIX class GUID and signature counts. The remaining 15,150 payloads have RIFF form `EBXS`. All indexed EBX payloads were readable. The accepted `EBX\0` corpus contained zero reflection-free files.

The exported `audio/physicsprops/impact/dgo_phys_impact_metal_rubber` sample has four EFIX GUIDs and three signatures. The first three GUIDs pair positionally with the signatures and match embedded RFL2 keys. The fourth GUID has no matching RFL2 key. Both exported instances use paired slots and decode as `SoundAsset` and `AudioPatchConfigurationData`. The SDK accepts trailing GUIDs and requires a GUID/signature pair for class resolution.

The 10,928-byte `EBXS` export of `items/bkrails/own_bkrails_generic_curvedroundrailangledtall_00002_ecs_ecsprefab.nopolicy` contains EBXD, EFIX, EBXX, and RFL2 at payload offsets 20, 3848, 4884, and 5700. A diagnostic SDK build that changed only the RIFF form check resolved its root as `EcsRuntimePrefabAsset` and decoded its partition GUID, name, and entity table with the existing parser. The [frostbite-formats EBX documentation](https://docs.rs/frostbite-formats/latest/frostbite_formats/ebx/index.html) also describes both forms as using the same chunk structure.

A repeat scan through the SDK's asset type index resolved 170,151 of 185,301 roots after the EFIX fix. The diagnostic SDK resolved all 185,301 roots on head 625200, including the remaining 15,150 EBXS payloads. Property decoding was spot-checked on the rail prefab. Project replacement validation still needs regression coverage when the form check is enabled in the production SDK.

For CAS codec `0x0f`, the high byte of the big-endian decoded-size word indicates dictionary use. The head 625200 base InitFS inventory and a byte scan of all 134 decoded payloads (732,884 bytes) yielded no named candidate or standard Zstandard dictionary magic (`37 a4 30 ec`). That scan covers standard dictionaries present directly in the payloads. Raw-content dictionaries and nested encodings remain possible. The neighboring `frostbite-formats` project's changelog reports no codec `0x0f` in its survey of 11.5 million stock and mod CAS block headers. Keep flagged blocks unsupported until a sample and its matching dictionary are available.

## 2. Asset tree, filtering, and right-hand panels

- **Filter/tree** (`start_asset_filter` = `sub_7FF71D94EEA0`) \[D\]:
  - The search box matches name, or type with a `*type` prefix. There's also a type filter, "Edited only", and a view mode.
  - Paths are split on `/` into a sorted folder map. Folders show as "name (count)", with an "N assets / M root folders" footer.
- **Select** (`start_asset_decode`): bytes come from project edits if present, else native. The EBX is parsed by the RIFF parser (EBXD/EFIX/EBXX/REFL/RFL2). Undecodable boxed values are kept raw.
- **Panel dispatch** (`sub_7FF71D950330`) \[D\] uses an is-a check on reflected types:
  - Texture types → texture preview and import/export
  - Rigid/Skinned mesh → model preview
  - MovieTexture2Asset → WebM player
  - NewWave/LocalizedWave → audio (vgmstream)
  - LuaAsset → source
  - ClipControllerAsset → animation
  - anything else → PROPERTIES table of boxed values (Export raw / Import EBX / Revert)
- **Blueprint view** (`sub_7FF71D98F4B0` plus `sub_7FF71DBC9F10`): nodes come from blueprint objects, edges from `EventConnections`, `PropertyConnections` and `LinkConnections`. Child blueprints open by double-click. Search, "Connections only" and mapping limits are available.

## 3. How assets link into one cosmetic

Scan: `CosmeticService::scan` = `sub_7FF71DA98E40` \[D\]. It takes EBX under `items/` (ownables named `own_*`) and categories from `DelMarItemTypeAsset`. Boards, trucks, stickers, player cards and skin tones are special-cased. Results are cached in `cosmetics.bin`.

1. Item EBX → `ItemData` (`DelMarCustomizationItemData`, base `DelMarBaseItemAsset`): `AssetTypeId`, `HashedAssetKey`, **`AssetPaths[]`**.
2. AssetPaths → `AppearanceShaderExpressionPreset` per material section (`ParamInfo[] {ParamKey, Value}`).
3. Geometry chain (`sub_7FF71DA970D0`, depth-bounded, rejects cycles): `DingoMorphLiteAsset.Mesh` / `DingoMorphPreset.Preset` / `ReferenceMesh` / `ObjectBlueprint.Object.Mesh` → Skinned/RigidMeshAsset → `MeshSetResource` → MeshSet plus chunks.
4. Material (`sub_7FF71DB47D00`): finds the compiled ShaderBlockDepot row containing the mesh material key, then the authored colour texture. Fallback is `neutral_packed`.
5. Visibility: `DingoCustomizationSlot` plus `DingoSlotHidingDefinitionAsset` (HidesHeadMesh/BodyMesh, CutLine, CulledRegions).
6. Registration: listed in a `DelMarItemCollectionAsset`. Bundle owner comes from the `*_cas_main_bundlereftable` (sorted hashes, full/short alias pairs).
7. Extras: colour items, hair colours, VFX (`SkaterVfxEffectsAsset`), gameplay effects (GameStateEnums), board and tattoo compositor Lua.

## 4. 3D mesh viewer

Start with a headless MeshSet decoder and capture performance baselines from the original Studio on the same machine. Those two tasks can run independently. The implementation plan below builds toward matching the original's observable functionality and speed.

### Reference behavior

The findings come from a REA/IDA memory-image analysis of the reference Studio executable with SHA-256 prefix `fa0b4843` and suffix `0a10`. Function addresses in the internals notes apply to that image. See the [interface notes](INTERFACE.md).

- **Geometry [D].** `start_model_decode` (`sub_7FF71D9663B0`) leads into the MeshSet decoder (`sub_7FF71DA47E50`). A model EBX can reference a MeshSet RES, which supplies LOD and section metadata and identifies the geometry chunks. The decoder handles rigid, skinned and composite layouts, including current and legacy Skate variants. Observed inputs include UV0 Half2/Float2/Half4, UV1 Float2/Half2, vertex colors, blend weights, triangle-list sections and 16- or 32-bit indices. Preview assembly builds normals and associates sections with submaterials.
- **Materials [D].** The resolver uses the mesh section's material key to locate a compiled shader binding or `ShaderBlockDepot` row and find the authored color texture. The color texture fallback is `common/textures/default/neutral/neutral_packed`.
- **Rendering [S].** `Dx12ModelPreview` and the shader strings identify an original-game path using shipped bytecode, native preview materials and preview lighting, plus a compatibility HLSL path with material textures, opacity textures and UDIM arrays. The exact path-selection rules, pipeline and resource bindings across permutations, and lighting equivalence still need verification.
- **Viewports [S].** Assets has an inline mesh preview. The Models browser lists MeshSet resources and displays the selected LOD, vertex, triangle and section counts, and Fit (F). The binary identifies section, skeleton, body-shape, deformation and ClipController preview controls. Cosmetics adds a player-model toggle and placement overlays. The shader inspector exposes a native GPU draw count and a retry action. Live interaction details still need capture.
- **Cosmetic assembly [D/S].** A wearable resolves `AssetPaths` through appearance presets and a depth-bounded, cycle-safe geometry chain to mesh EBX, MeshSet RES and chunks. Presets carry section parameters. Slot hiding, cut lines and region-culling data describe which parts of the mannequin to hide. Reference identifiers include base body, head and underwear meshes, a stock skateboard, sock preview shoes and sticker placement. See the cosmetic resolution section above.
- **Threading [D/S].** Studio uses worker and completion callbacks for long tasks. Its UI text describes decoding off the UI thread and DX12 uploads on the render thread. Queue sizing, caching behavior and measured timings are open.

### Implementation plan

1. **Capture the reference baseline.** Record the Studio binary hash, Skate build and asset identifiers, GPU and driver, viewport size, display refresh and present settings. Start with head 625200 and add a verified legacy fixture. Include a small rigid mesh, several LODs, a skinned wearable, a composite mesh, an alpha or UDIM material, and a skateboard or sticker. Record available entry points, controls, section counts, screenshots under the same camera and lighting, and any material or shader fallback. Start the decoder while reference UI capture is pending.
2. **Decode geometry in `reskate::sdk`.** Use `FrostbiteAssetManager` and existing extraction precedence for EBX, RES and chunks. Produce LODs, bounds, vertex streams, section ranges, material keys and skinning metadata. Validate counts, offsets, strides, indices and chunk sizes before allocating or reading. Start with a shipped rigid fixture. Use a CLI diagnostic proposed as `mesh-info` and CTest fixtures to check counts, bounds, section ranges, both index widths, truncation and legacy decoding before expanding to skinned and composite data.
3. **Get the first frame in a reusable DX12 viewport.** Place renderer code in `src/studio` and share it between the Assets inspector, Models browser and later the Cosmetics view. Start with a simple compatibility material and one real mesh. Implement fit, orbit, pan, zoom, resize, LOD and section selection, counts and loading or error feedback. Match observed controls and defaults from step 1. Confirm only the currently selected asset can update the viewport during rapid changes.
4. **Resolve and render authored materials.** Resolve per-section depot bindings, texture references and cosmetic overrides. Reuse SDK texture reading where appropriate and extend it for GPU-ready mip chains, array slices and required formats. The existing `read_texture_preview` returns a display-oriented BGRA preview of one slice or face. Verify color, normal, packed surface data, opacity and UDIM mapping independently. Compare material assignment and fixed-camera captures, including assets with missing authored textures.
5. **Add the shipped-shader path.** Establish the reference pipeline and binding contract from representative assets. Resolve shader permutations, vertex layouts, root signatures, constants, textures, blend and depth state, and preview lighting. Validate pipeline creation and native draw coverage per section. Record reasons for compatibility draws and use fixtures to lock down the path-selection behavior observed in the reference. Compare like-for-like shading modes for correctness and speed.
6. **Add skins, deformation and cosmetic context.** Extend the shared renderer for skeleton pose and GPU skinning, then implement verified body-shape and ClipController behavior. Resolve ownables into meshes, presets, slots and hidden regions. Add mannequin parts, board assembly and placement overlays where verified. Test moving poses, UV seams, visible body regions, transparent materials and placement in fixed-camera captures.
7. **Optimize the measured bottlenecks.** Reuse `core::TaskQueue`, stop tokens and the workspace's generation check so superseded jobs exit and stale completions cannot replace the selected model. Track resolve, CAS read/decompression, decode, texture readiness, upload, pipeline creation and first present separately. Use bounded CPU/GPU caches keyed by installation, asset source or revision, LOD, and relevant material or shader state. Invalidate changed dependencies and retire GPU allocations after their fences complete. Profile rapid selection, LOD switches, repeated opens and sustained orbit before tuning upload batches, pipeline reuse or mip scheduling.
8. **Run the parity checks before calling it matched.** Run both applications in Release on the same hardware and data. Measure from selection to the first visible geometry and separately to the first fully shaded present. Compare cold and warm opens, LOD switches, rapid selection, and CPU and GPU frame times while orbiting. Record median and p95 over repeated runs, plus peak and retained RAM/VRAM during a repeat-open loop. Use external presentation traces or frame capture for both apps where available and label instrumented stage timings as ModStudio-only. Check the same LOD, camera, resolution and shader mode so an early low-detail or compatibility frame cannot substitute for a full-quality result.

### Acceptance evidence

| Area | Evidence required |
| --- | --- |
| Functionality | Same supported fixture set and controls observed in the reference. Match geometry counts, LOD selection, section material assignment and the expected cosmetic visibility and placement. Compare fixed-camera captures and review any visual differences. |
| Responsiveness | Compare cold and warm selection latency, first fully shaded frame, LOD switch latency and median/p95 orbit frame times per fixture. Target reference speed or better. Set the measurement tolerance from repeat-run variance before evaluating results. |
| Stability and resource use | Track memory and VRAM over repeated opens, instrument canceled requests and verify there are no stale views, unbounded growth or device errors in selection and resize stress runs. |

Reference timing values and live shader coverage are pending. Store capture metadata and results with the fixtures when collected. Keep any temporary benchmark drivers under `scripts/` and use finite run timeouts.

## 5. Creating a cosmetic and building a compatible mod

`create_cosmetic` = `sub_7FF71DBD7ED0`:

1. Reads the donor item (`ItemData.AssetPaths`). Validates the name (1–64 ASCII) and that it's unique.
2. Clones the item partition with a new `HashedAssetKey`. Creates appearance aliases `ReSkateMat1_…`.
3. Inserts the alias pair into the character bundle-reference table. Appends to the item collection (1–64 items).
4. Textures: PNG/DDS → BC7/BC3 via DXTex. They must match the original dimensions, format, mips and array layout. Rime resolution textures and thumbnails are built too.
5. Colour items, slot hiding, VFX, effects. With material aliases, it checks the SkaterLoader Lua source SHA-256.
6. Shader donor swap needs the same render category, matching vertex/weight streams, and matching texture dimensionality.

Mod build: `ModCompiler::build` = `sub_7FF71DB014F0`:

- Verifies the build. Merges costume registries (three stock SHA-256s are pinned).
- Writes `Patch/`: new CAS archives (index 1–255), binary bundles, a perfect-hash TOC, updated `layout.toc` superbundles/installChunks, and `initfs_win32`.
- Staging is a dedicated folder with a `.reskate-studio-staging` marker.
- Deploy (`sub_7FF71DA9C160`) is transactional: mutex, no links/junctions, `.reskate-studio-patch` marker, `.ReSkateStudio-last-deploy.db` receipt. It installs as `Mods/<name>` for ReSkateLauncher. Undo uses `restore`.

## 6. 3D scene file to map

1. **Import:** Blender runs headless with the bundled add-on on a `.blend` or `.fbx`. Output goes to a dedicated folder: `map.json`, GLBs, assets, and a conversion report. Progress comes via `RESKATE_MAP_PROGRESS=`.
2. **Analyse** validates the `map.json` schema:
   - materials: donor\_material\_packed, surface type, alpha mode, texture extension, audio
   - collision shapes, lights, audio volumes/emitters, interaction prefabs
   - NPC routes (16-bit link limit)
   - loading screen, map image/logo
3. **Compile** (`MapCompiler::compile`, 83 KB, read from strings):
   1. Index assets and resolve donors (`bam_levelroot`, `dingolevel_root`).
   2. Load shader-state and texture lookup tables, plus mesh, material, collision and tangent templates.
   3. Encode textures, author material blocks and LOD groups.
   4. Build render and collision objects, WorldPartition streamed cells, and vista proxies.
   5. Build the level graph.
   6. Bake GI / Enlighten probes.
   7. Add lights, TOD, reflections, audio, NPC routes, bus stops, spawn, the pause map and the loading screen.
   8. Package one native Patch. This needs the persistent-catalog build.
4. **Deploy** under Mods; pick it from the ReSkate map list.

## 7. Projects, fbproject → fbmod, merging fbmods

- **.fbproject:** magic `RSPROJT1`, version 1–2, profile "Skate". Resources are `ebx:` `res:` `chunk:` `initfs:` `bundle:` `embedded:`, plus bundle/superbundle and linked lists, all bounds-checked. Legacy Frosty projects (`FROSTY`) are converted on open.

  The implemented v2 EBX-only subset was checked against empty, single-edit and 15-edit saved projects. All integers in this subset are little-endian. Text uses a u32 byte length. After the magic and u32 version come the profile, u32 head, and five text fields (title, author, category, version, description). The samples have 44 zero bytes before the u32 resource count. Each replacement stores kind 1, its name, 24 zero bytes, the 16-byte partition GUID from EFIX, 36 zero bytes, u32 all-ones, a counted list of bundle names, nine zero bytes, and a u64-sized raw EBX payload. The reader rejects populated unsupported fields to prevent data loss.

  Version 1 omits the per-resource partition GUID and the last five of the nine bytes after the bundle names. The reference CLI reader branches at RVAs `0x105161` and `0x105415` for these fields. Its `project-info` command accepted a v1 fixture derived from a reference-saved EBX project. Studio opens both versions and writes v2 using the partition GUID from the payload's EFIX chunk.

  The project reader also accepts the Frosty v9–17 Skate subset containing plain RIFF EBX replacements. It migrates the head, text metadata, replacement bytes, and bundle names to Studio v2. Timestamp fields are ignored. Projects with images, linked or added resources, custom edits, RES, or chunks are rejected until their data can be preserved. The reference CLI accepted synthetic EBX replacement probes for all nine versions and an EBX-plus-RES v14 probe. A local Studio project, `D:/Downloads/dickies_tightcrop_blue_trim.fbproject`, provides a separate reference fixture with 12 EBX, RES, and chunk records for mixed-resource layout verification.

  Studio v2 open/save supports EBX, RES, and chunks, with bit `0x100` marking an added resource. After the name, the reader preserves a length-prefixed user-data string, RES type and ID, RES metadata with a 64-bit length, the EBX partition GUID slot, and the shared chunk metadata and first-mip fields. The payload follows three counted lists of length-prefixed strings (bundles, superbundles, and links) and a zero byte. The mixed fixture contains seven EBX, three RES, and two chunks. Its resaved copy was accepted by the reference CLI. Saves group and sort records by kind and name. Top-level lists and other resource kinds remain unsupported. FBMOD v6 export supports EBX, RES, and chunks. Chunk superbundle export uses the reference mapping for win32/items.
- **Export:** refreshes native assets and resolves custom shader aliases (they must not collide with native keys). Writes a Frosty-compatible FBMOD: magic `FROSTY\0\x01`, version 1–6, profile, **game head**, metadata, icon, screenshots, resource table plus payload manifest, CAS-block-compressed payloads.
- **Several fbmods** (Mods tab):
  - load order (add/remove/move/enable)
  - a warning when "authored for game head X, current head is Y"
  - conflict table per shared resource: Auto merge / Identical / Selected mod / Load order (last enabled wins) / Blocked
  - cosmetic registrations merge automatically; bundle placements are combined
  - a load order with any Blocked overlap can't be built
  - then BUILD PATCH → DEPLOY → UNDO

## 8. How it blocks incompatible data

- **Exact build gate:** encrypted SHA-256 manifest of 15 files → `UnsupportedBuild`.
- **Format guards:** bounds checks on every TOC/bundle/CAS/EBX/MeshSet/texture read; about 250 "differs / changed / collides / round-trip" errors.
- **Build-time identity checks:**
  - "mod resource is missing from this game build"
  - unknown bundle hash or superbundle
  - EBX/chunk/MeshSet RID/texture key "collides with installed content"
  - donor "no longer matches the asset database"
- **Hash-pinned donors:** stock costume registries, SkaterLoader Lua, a seven-block costume material depot.
- **Round-trip verification** of every binary edit (aliases, shader bindings, Lua, morphs, CoreMap…).
- **Native costume mods:** exactly one recipe witness, five asset roles, exact native extent.
- **Merge rules:** game-head warning, Blocked overlaps, item partitions with conflicting roots rejected, additive-only bounded tables.
- **Deploy safety:** one deployment at a time, no links, ownership markers, undo receipts, an unmanaged Patch is left untouched.

## Gaps

- MapCompiler and the bake shader maths were only read through strings (the functions are too big to decompile).
- The supported-build manifest wasn't decrypted.
- TOC/FBMOD field orders come from one decompiler read and weren't cross-checked against real files.
