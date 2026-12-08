# ReSkate CLI Specification (`reskate_cli.exe`)

> **Target:** `D:\Applications\ReSkate Studio\reskate_cli.exe` (unpacked memory dump, image base `0x7FF69A7D0000`, `15,709` procedures, `7,814` strings)  
> **Tags:** **[D]** verified directly in binary/runtime, **[S]** derived from `.rdata` strings (`0x7FF69ACA5120`–`0x7FF69ACAA164`), **[I]** inferred.

---

## 1. Invocation & Exit Codes

```text
usage: reskate_cli <command> <path> [arguments]
```

### Exit Codes
- **`0`**: Command succeeded **[I]**.
- **`1`**: Runtime / I/O / validation failure (exception caught or operation failed) **[I]**.
- **`2`**: Missing/invalid arguments, unknown command, or `--help` (prints usage to stdout/stderr) **[D]**.

### Output Format Convention
All commands emit plain-text `key=value` pairs (single-line or multi-line structured records) to `stdout` and errors/warnings to `stderr` **[S]**.

---

## 2. Primary Subcommands (`usage:` Banner) [D] / [S]

### 2.1 Asset & Archive Inspection
| Command | Signature & Flags | Output Fields / Notes |
| :--- | :--- | :--- |
| `layout` | `<game-root> [--patch]` | Reads `Data/layout.toc` (and `Patch/layout.toc` with `--patch`): `superbundles=`, `bundles=`, `ebx=`, `resources=`, `chunks=` **[S]** |
| `layout-cas` | `<game-root>` | Inspects `layeredInstallChunkFiles` / `unlayeredInstallChunkFiles`, catalog & archive IDs (`padding=0x`, `catalog=0x`, `archive=`) **[S]** |
| `layout-roundtrip` | `<game-root>` | Round-trip tests `layout.toc` serialization: `source-bytes=`, `encoded-bytes=`, `body-identical=` **[S]** |
| `assets` | `<game-root> [--patch]` | Indexes all EBX/RES/Chunk assets **[S]** |
| `patch-audit` | `<game-root>` | Audits `Patch/` contents: `patch-assets=`, `patch-ebx=`, `patch-resources=`, `patch-chunks=`, `mesh-resources=`, `texture-resources=`, `physics-resources=`, `ownership-headers=`, `added-assets=`, `stock-replacements=` **[S]** |
| `read` | `<game-root> <ebx\|res\|chunk> <name>` | Reads a single asset: `superbundle=`, `bundle=`, `guid=`, `resource-id=`, `resource-type=`, `encoded=`, `decoded=`, `expected=` **[S]** |
| `validate` | `<game-root>` | Validates located assets & EBX decoding: `decoded-assets=`, `decoded-ebx=` **[S]** |
| `cas` | `<game-root> ...` | CAS archive / decompression inspection **[S]** |
| `toc-stock` | `<game-root>` | Verifies stock TOC / Oodle CAS round-trip (`flags=`, `decoded-bytes=`) **[S]** |
| `initfs-info` | `<game-root>` | Inspects encrypted `Data/initfs_win32` entries **[S]** |
| `initfs-stage` | `<game-root> <staging-root> <entry> <input> [<entry> <input> ...]` | Rebuilds the base archive with exact-name replacements and writes `Patch/initfs_win32` under an existing staging directory. Requires a separate staging root and a new output file. |
| `initfs-project-set` | `<input.fbproject> <output.fbproject> <entry> <input> [<entry> <input> ...]` | Saves exact-name InitFS replacements in a Studio v3 project. Later calls can update an existing replacement. |
| `initfs-stage-project` | `<game-root> <staging-root> <input.fbproject>` | Applies the project's saved InitFS edits to a copy of the base archive and writes `Patch/initfs_win32` under an existing staging directory. |
| `project-info` | `<file.fbproject>` | Inspects `.fbproject`: `title=`, `author=`, `profile=`, `head=`, `added`, `bytes=` **[S]** |
| `fbmod-info` | `<file.fbmod> [--verbose]` | Inspects `.fbmod`: `version=`, `title=`, `author=`, `profile=`, `head=`, `costume=`, `added=`, `marker=`, `marker-bytes=`, `witness=` **[S]** |

### 2.2 EBX & Schema Commands
| Command | Signature & Flags | Output Fields / Notes |
| :--- | :--- | :--- |
| `ebx` | `<game-root> <asset>` | Dumps EBX structure **[S]** |
| `find-name` | `<game-root> <substring> [limit]` | Case-sensitive substring search of lowercase EBX and resource names. Prints `ebx <name>` or `res <name>` and ends with the number printed as `matches=`. Defaults to 100 results and treats a zero limit as one. **[D]** |
| `find-type` | `<game-root> <root-type>` | Finds EBX assets by root reflected type **[S]** |
| `ebx-values` | `<game-root> <asset>` | Dumps decoded EBX instances & boxed/scalar fields (`instance=`, `partition=`, `class=0x`, `offset=`, `fields=`, `size=`) **[S]** |
| `res-info` | `<game-root> <asset> [--patch]` | Prints the RES source bundle, encoded and decoded byte counts, and up to the first 32 decoded bytes as lowercase hex. **[D]** |
| `ebx-roundtrip` | `<game-root>` | Validates EBX decode/re-encode round-trip (`rebuilt-ebx=`) **[S]** |
| `donors` | `<game-root>` | Lists available donor assets (`RigidMeshAsset`, `PhysicsAsset`, `ObjectBlueprint`, `LayerData`, `SubWorldData`, `DetachedSubWorldData`, `MeshVariationDatabase`) **[S]** |
| `ebx-author` | `<game-root> ...` | Authors test EBX/mesh/physics/MVDB/subworld/layer assets (`texture=`, `mesh=`, `physics=`, `blueprint=`, `layer=`, `subworld=`, `mvdb=`, `physics-resource=`, `collision-wired=`) **[S]** |
| `schema` | `<game-root> <ebx-asset>` | Dumps EBX reflection schema (`data=0x`, `exported=`, `offset=0x`, `descriptor=`, `fixup=`, `align=`, `class=`, `category=`, `type=`, `data-prefix=`) **[S]** |

### 2.3 Media, Textures, Meshes & Levels
| Command | Signature & Flags | Output Fields / Notes |
| :--- | :--- | :--- |
| `textures` | `<game-root>` | Validates texture decoding (`decoded-textures=`) **[S]** |
| `meshes` | `<game-root>` | Validates MeshSet decoding & material resolution (`decoded-meshes=`, `resolved-materials=`, `udim-materials=`, `material-warnings=`, `material-warning-reason=`) **[S]** |
| `mesh-author` | `<game-root> ...` | Authors/tests MeshSet resources & LOD simplification (`simplify-check`, `--ratios`, `--distances`, `--error-per-metre`; `decoded-triangles=`, `decoded-vertices=`, `chunk-bytes=`, `resource-bytes=`) **[S]** |
| `tangents` | `<game-root>` | Inspects tangent frame encoding (`samples=`, `frames=`, `up-face=`) **[S]** |
| `audio` | `<game-root> <asset-name>` | Inspects `NewWave`/`LocalizedWave` audio (`catalog-type=`, `type=`, `channels=`, `sample-rate=`, `duration=`, `codec=`, `segments=`, `wave-bytes=`) **[S]** |
| `webm` | `<game-root> <asset-name>` | Inspects `MovieTexture2Asset` WebM (`bytes=`, `size=`, `fps=`) **[S]** |
| `video` | `<game-root> <ebx-asset>` | Tests WebM video & audio frame decoding (`width=`, `height=`, `timestamp=`, `frame-bytes=`, `playback-timestamp=`, `audio-bytes=`) **[S]** |
| `lua` | `<game-root> <asset-name>` | Inspects `LuaAsset`/`LuaScript` (`resource=`, `source=`, `lines=`) **[S]** |
| `levels` | `<game-root> [limit]` | Lists level containers (`level-containers=`) **[S]** |
| `level-preview` | `<game-root> <ebx-asset>` | Traverses level placements (`placements=`, `unique-meshes=`, `unique-vertices=`, `unique-triangles=`, `expanded-vertices=`, `expanded-triangles=`, `material-variants=`, `visited-objects=`, `visited-containers=`, `elapsed-seconds=`) **[S]** |
| `map` | `<scene-or-dir>` | Inspects/exports map scene geometry (`objects=`, `materials=`, `glb-files=`, `vertices=`, `triangles=`, `collision-objects=`, `collision-triangles=`, `collision-resources=`, `collision-parts=`, `unique-collision-files=`, `unique-collision-triangles=`) **[S]** |

### 2.4 Cosmetics, Mods & Maps (Authoring & Deployment)
| Command | Signature & Flags | Output Fields / Notes |
| :--- | :--- | :--- |
| `cosmetics` | `<game-root>` | Scans cosmetic catalog (`cosmetics=`, `board-cosmetics=`, `warnings=`, `character-preview-*`) **[S]** |
| `cosmetic-audit` | `<game-root>` | Audits all cosmetics across slots (`SUMMARY`, `FAILURES_BY_SLOT`, `UNCOVERED_BY_SLOT`, `UNMATCHED_BY_SLOT`, `DEGRADED_BY_SLOT`, `loaded=`, `failed=`, `uncovered=`, `unmatched=`, `degraded=`) **[S]** |
| `native-costume-info` | `<game-root> <file.fbmod>` | Inspects native costume group in `.fbmod` (`preset=`, `mode=`, `mesh-rid=`, `textures=`, `geometry-chunks=`, `morph-chunks=`, `marked-resources=`) **[S]** |
| `native-costume-donors` | `<game-root>` | Lists compatible native costume donors (`instances=`, `partitions=`) **[S]** |
| `native-costume-build` | `<game-root> <package-dir> <out.fbproject\|out.fbmod>` | Validates and builds a native costume package (`preset=`, `package-bytes=`) **[S]** |
| `compile-mod` | `<game-root> <staging-root> <mod1.fbmod> [...]` | Compiles one or more `.fbmod`s into a `Patch/` staging directory (`tocs=`, `bundles=`, `cas=`) **[S]** |
| `deploy-mod` | `<game-root> <staging-root> <mod-folder>` | Studio publishes a staged `Patch/` with `layout.toc` as a new `Mods/<mod-folder>` and prints `mod=`. The reference also reports `backup=`, `retired-patch=`, and `files=`. **[S]** |
| `shadow-profiles` | `<game-root>` | Inspects shadow profile components/assets **[S]** |
| `compile-map` | `<game-root> <map.blend\|normalized-map> <staging-root> [options] [enabled.fbmod ...]` | Compiles a custom map from `.blend`/`.fbx` or normalized `map.json` into a native `Patch/` **[D]** |

#### `compile-map` Flags [D] / [S]
- **Deployment & Blender:** `--deploy`, `--mod-folder <name>`, `--blender <blender.exe>` (or `RESKATE_BLENDER` env var)
- **Pause Map & TOD:** `--pause-map <2d|3d>`, `--time-of-day <morning|noon|afternoon|evening|night>`
- **Streaming & LODs:** `--stream`, `--no-stream`, `--cell-size <200|100|50>`, `--cell-load-distance <m>`, `--vista-ratio <x>`, `--vista-error <m>`, `--no-lods`, `--lod-ratios <a,b,...>`, `--lod-distances <m,m,...>`, `--lod-min-triangles <n>`
- **Lighting & GI:** `--no-gi`, `--enlighten`, `--enlighten-open-sky`, `--bam-lighting`, `--no-bam-lighting`, `--no-live-tod`, `--no-auto-reflection`, `--gi-intensity <x>`, `--gi-enlighten-gain <x>`, `--gi-enlighten-spacing <m>`, `--gi-rays <n>`, `--gi-lods <1-4>`, `--gi-sky <lux>`, `--gi-sun <lux>`, `--gi-bounce <x>`, `--gi-sun-rotation <x,y>`
- **Outputs:** `render-cells=`, `vista-cells=`, `lod-meshes=`, `lod-triangles=`, `vista-triangles=`, `lights=`, `tod-lights=`, `collision-stream-bundles=`, `shadow-profile-bundles=`, `shadow-profile-assets=`, `shadow-profile-components=`, `gi-cells=`, `gi-probes=`, `included-mods=`, `conflicts=`, `toc=`, `cas=`, `layout=`, `deployed=`

### 2.5 Animation Commands (`usage:` Banner) [D]
| Command | Signature & Flags | Output Fields / Notes |
| :--- | :--- | :--- |
| `animation-info` | `<game-root> <clip> [--project <file.fbproject>]` | Prints `duration=`, `fps=`, `channels=`, `joints=`, `skeleton=`, `rig=`, `dof=` **[S]** |
| `animation-export` | `<game-root> <clip> <output.fbx> [--project <file.fbproject>]` | Exports clip to FBX (`exported=`) **[S]** |
| `animation-import` | `<game-root> <clip> <input.fbx> <output.fbproject\|output.fbmod> [--take N] [--project <file.fbproject>]` | Imports FBX animation take into `.fbproject` or `.fbmod` (`resources=`, `saved=`) **[S]** |
| `fbx-animation-info` | `<file.fbx>` | Inspects FBX takes (`takes=`, `take=`, `duration=`, `fps=`, `tracks=`, `joints=`) **[S]** |

---

## 3. Additional Internal / Diagnostic Subcommands [S]

Discovered in `.rdata` (`0x7FF69ACA57D8`–`0x7FF69ACA90B0`); not listed in the top-level `usage:` banner:

- **Cosmetics & Skins:**
  - `skin-tone-create <game-root> <skins.json> <output.fbmod|output.fbproject> [--deploy <mod-folder>]`
  - `cosmetic-thumbnail-test <game-root> <donor-item-asset> <image> <out-prefix>`
  - `cosmetic-mesh-import <game-root> <donor-item-asset> <model.glb|fbx> <output.fbproject|output.fbmod>`
  - `cosmetic-create-probe`, `cosmetic-texture-probe <image>`, `cosmetic-effect-probe`, `costume-registry-probe <game-root>`, `cosmetic-material-probe <game-root>`
  - `appearance-parameters <game-root> <asset>`
- **Textures & Shaders:**
  - `texture-png <game-root> <resource> <out.png>`, `texture-dds <game-root> <resource> <out.dds>`
  - `texture-clone-test <game-root> <texture-ebx> <image> [slice] [out.dds]`
  - `texture-clone-bench <game-root> <texture-asset> <count>`
  - `shader-params <game-root> <material-key>...`
  - `material-constants <game-root> <param-hash> <out-dir> [limit]`
  - `water-textures <game-root>`
- **EBX, Assets & Physics:**
  - `dump-res <game-root> <resource-type> <name-substring> <out-dir> [limit]`
  - `ebx-raw <game-root> <ebx-name> <output-file> [--patch]`
  - `ebx-imports <game-root> <file.ebx> [--patch]`
  - `ebx-references <game-root> <asset> [asset...]`
  - `ebx-rewrite-diff <game-root> <asset>`
  - `ebx-file <file.ebx>`
  - `find-string <game-root> <substring> [name-prefix]`
  - `find-importers <game-root> <name-prefix|-> <ebx-name>...`
  - `find-type-usage <game-root> <type-substring> [limit]`
  - `field-histogram <game-root> <field> [asset-prefix]`
  - `asset-bundles <game-root> <ebx-name>...`
  - `physics-materials <game-root> <substring> [--patch]`, `physics-roundtrip`
- **Meshes & Tangents:**
  - `mesh-sections <game-root> <substring> [limit] [--patch]`
  - `mesh-elements <game-root> <name-substring> [limit]`
  - `mesh-bounds <game-root> <substring> [--patch]`
  - `mesh-sections-selftest`
  - `tangent-roundtrip <game-root>`
  - `tangent-samples <game-root> <count> <out.csv>`
- **GI / Enlighten & Lighting:**
  - `gi-export <game-root> <level-asset> <out-dir> [enlighten-asset...] [--patch]`
  - `gi-selftest`, `gi-inspect`, `gi-ebx-test`
  - `lighting-scan <game-root> <x0 y0 z0 x1 y1 z1> [bundle-substring]`
  - `enlighten-db-selftest <default.bin> <default.meta>`
  - `enlighten-input-selftest`, `enlighten-sky-test`
