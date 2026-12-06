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

- `start_model_decode` = `sub_7FF71D9663B0`.
- MeshSet decode (`sub_7FF71DA47E50`): Rigid/Skinned/Composite, current vs legacy layout, UV0 Half2/Float2/Half4, UV1, colour, weights, triangle-list sections.
- Preview mesh build (sections → submaterials), then material resolution.
- Two shading paths: the "original game shader" (the game's shipped bytecode run in DX12, with native lighting), and a "compatibility shader" (Studio's HLSL using material/opacity textures and UDIM arrays).
- It shows LODs, sections, skeleton, body shapes, deformation, animation, a mannequin (base body/head/underwear meshes), the stock skateboard, and sticker positions.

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
