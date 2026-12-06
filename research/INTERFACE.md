# ReSkate Studio — Interface & UI Layout Specification

> **Target:** `D:\Applications\ReSkate Studio\ReSkate Studio.exe` (unpacked memory dump, image base `0x7FF7B4F40000`)  
> **UI Framework:** Dear ImGui over DirectX 12 + Win32 (`sub_7FF7B4FED640`) **[D]**  
> **Tags:** **[D]** verified directly in decompiler, **[S]** strings/RTTI only, **[I]** inferred.

---

## 1. Root Window & Global Shell (`sub_7FF7B4FED640`) [D]

The main application renders a borderless fullscreen ImGui window (`"Studio"`, flags `139567`) divided into four fixed regions:

1. **Left Navigation Sidebar (`sub_7FF7B4FEE370`):** `160 px` wide, full height.
   - Brand header at top: `"ReSkate"` (offset `+15, +18`) and `"STUDIO"` (offset `+17, +55`) with accent bar.
   - Scrollable child `"navigation"` (`144 px` wide, `height - 160 px`, starting at `y = 99 px`) containing 7 vertical tab buttons (`148 x 40 px`, `"##tab"`):
     1. `"ASSETS"` → Page `1`
     2. `"MODS"` → Page `11` (`0xB`)
     3. `"COSMETICS"` → Page `7`
     4. `"CUSTOM MAPS"` → Page `12` (`0xC`)
     5. `"SCENE EDITOR"` → Page `13` (`0xD`)
     6. `"PROJECT"` → Page `15` (`0xF`)
     7. `"SETTINGS"` → Page `16` (`0x10`)
   - Active tab highlights with a left accent stripe and inverted text color; hovered tab renders a subtle highlight.

2. **Top Header Bar (`sub_7FF7B4FEDFA0`):** `50 px` tall, spanning `x = 178 px` to right edge.
   - **Left:** Active section title (`"ASSETS"`, `"MODS"`, `"COSMETICS"`, `"CUSTOM MAPS"`, `"SCENE EDITOR"`, `"PROJECT"`, or `"SETTINGS"`), mapped via `sub_7FF7B4FECC30`.
   - **Right-aligned action buttons:**
     - `"Export .fbmod"` (`140 x 28 px`, positioned at `width - 332 px`): Disabled unless a project has modified resources, cosmetics, or InitFS edits. Opens the `.fbmod` export flow (`sub_7FF7B50D3CF0`); if no saved resources exist, displays `"No saved resources to export. Press Ctrl+S to save your changes first."`.
     - `"Launch"` (`124 x 28 px`, positioned at `width - 184 px`): Launches the game (`sub_7FF7B503BC00`). On failure, opens modal `"Launch failed"` with error message and `"OK"` button.
     - `"X"` (`28 x 28 px`, positioned at `width - 44 px`): Sends `WM_CLOSE` (`0x10`) to the main Win32 window.

3. **Main Content Area (`"PageSurface"`):** Positioned at `(178, 87)`, size `(width - 196, height - 122)`. Dispatches `sub_7FF7B4FED870` based on active page ID (`0..17`).

4. **Bottom Status Bar (`sub_7FF7B4FEE9F0`):** Docked below `PageSurface`, showing active background task status and percentage progress (`"%d%"`) when jobs are running.

5. **Global Keyboard Shortcuts (`sub_7FF7B4FED640`):**
   - `Ctrl+S` (when not on Scene Editor): Save project (`sub_7FF7B50D7CC0`).
   - `Ctrl+Shift+S` (or secondary shortcut `565`): Save / alternate action (`sub_7FF7B50D8740`).

---

## 2. Page Dispatch Table (`sub_7FF7B4FED870`) [D]

| Page ID | Sidebar Tab | Function | Screen |
| :--- | :--- | :--- | :--- |
| `0` | Settings | inline | Overview (worker counts & asset count) |
| `1` | Assets | `sub_7FF7B5002360` | Asset Browser & Inspector |
| `2` | Assets | `sub_7FF7B50464C0` | Stub / redirect |
| `3` | Assets | `sub_7FF7B504B510` | Dedicated Shader Inspector |
| `4` | Assets | `sub_7FF7B500B1B0` | Dedicated Textures Browser |
| `5` | Assets | `sub_7FF7B5018080` | Dedicated Models (`MeshSet`) Browser |
| `6` | Assets | `sub_7FF7B502D950` | Levels & Sublevels Browser |
| `7` | Cosmetics | `sub_7FF7B506EA80` | Cosmetics Workspace |
| `8` | Assets | `sub_7FF7B5031650` | InitFS Editor |
| `9` | Assets | `sub_7FF7B5035030` | Lua Scripts Browser |
| `10` (`0xA`) | Assets | `sub_7FF7B5053040` | Audio & Video Browser |
| `11` (`0xB`) | Mods | `sub_7FF7B50BCD10` | Mod Load Order, Conflicts & Patch Builder |
| `12` (`0xC`) | Custom Maps | `sub_7FF7B50C4930` | Custom Map Compiler |
| `13` (`0xD`) | Scene Editor | inline | External Scene Editor Handoff (returns to Page `12`) |
| `14` (`0xE`) | Mods | `sub_7FF7B50CA930` | Deploy to Mods (standalone) |
| `15` (`0xF`) | Project | `sub_7FF7B50D1630` | Project Details & Modified Resources |
| `16` (`0x10`) | Settings | `sub_7FF7B50D8DE0` | Settings & Background Activity |
| `17` (`0x11`) | Mods | `sub_7FF7B50D8BB0` | Background Jobs Table |

Every frame also renders modal popups `sub_7FF7B5071EE0` (Rename custom cosmetic) and `sub_7FF7B50706E0` (Duplicate custom cosmetic).

---

## 3. Primary Screens

### 3.1 Assets (`sub_7FF7B5002360`) [D]

Two-pane split layout:

- **Left Pane (`"AssetBrowserPanel"`):**
  - Search input `"##AssetFilter"` with placeholder `"Search name or *type"`.
  - Kind selector `"##AssetKind"` (`"EBX assets"`, etc.).
  - Checkbox `"Edited only"`.
  - Type filter combo `"##AssetTypeFilter"` with `"Search type"` input (`"RootEbxTypes"`).
  - Tree view `"AssetTree"` splitting paths on `/`, showing `"%s  (%zu)"` folder counts.
  - Status messages: `"Searching assets..."`, `"Searching asset types..."`, `"Indexing level containers..."`, `"Connect to Skate in Settings."`, `"No assets match these filters."`.
  - Footer: `"%zu assets%s"`.

- **Right Pane (`"InspectorPanel"`):**
  - Header: `"##AssetTitle"` (with `" *"` if edited) and `"##AssetSubtitle"` (`"{} encoded bytes"`).
  - Empty state: `"Select an asset to inspect"` / `"Double-click an EBX asset to open its data."`.
  - Toolbar buttons: `"Open"`, `"Export raw"` (`*.*`, `.ebx`, `.res`, `.chunk`), `"Import EBX"` (`*.ebx`, `"Replace this asset's current edits with an exported .ebx file in the project."`), `"Revert asset"`.
  - Tab bar `"AssetInspectorTabs"` (`"InspectorTabs"`):
    - **`PROPERTIES`**: Structured EBX property table of boxed values (fallback message: `"No structured properties for this selection. Open a texture for a preview, or use Export raw for other resources."`), plus `"Inspect native shaders"` button when applicable.
    - **`MEDIA`**:
      - Texture preview (`"##AssetTextureSubtitle"`): `"Export PNG"` (`*.png`), `"Import PNG / DDS"` (`*.png;*.tga;*.jpg;*.jpeg;*.bmp;*.dds`), `"Export DDS"` (`*.dds`).
      - Mesh preview (`"##AssetModelSubtitle"`): `"Fit"` button, DX12 3D viewport.
      - Audio preview (`"##AssetAudioSubtitle"`): `"Play"`, `"Pause"`, `"Stop"` (`vgmstream`).
      - Video preview (`"##AssetVideoSubtitle"`): WebM playback.
    - **`INITFS`**: `"Browse and edit files embedded in Data/initfs_win32."` + `"Open InitFS editor"` button (routes to Page `8`).
    - **`BLUEPRINT`** (`sub_7FF7B50417C0`): Interactive node-link graph (`"%zu nodes  /  %zu links  /  %.0f%%    Wheel: zoom   Middle/right: pan"`). Includes `"Connections only"` filter, `"Mapping notes"` collapsible, and right-hand `"BlueprintDetails"` (`"NODE DETAILS"`) showing `"Identity"` (`Type`, `Field`, `Instance GUID`, `Asset`), `"Open list"` / `"Open child blueprint"` / `"Inspect source asset"` / `"Inspect resource"` buttons, `"Properties"` table (`Property` / `Value`), and `"Connections"` (`IN` / `OUT`). Double-clicking a child blueprint or list opens it; `"Back"` returns to the previous scope.
    - **`SCRIPT`**: `"##AssetLuaSource"` read-only source viewer (`"Select a LuaAsset to inspect its source."`).
    - **`SHADER`**: Shader inspector link / view.

### 3.2 Dedicated Asset Sub-Pages [D]

- **Shaders (`sub_7FF7B504B510`, Page `3`):** `"Back to assets"`, `"Expand inspector"`, `"Back"`. Sub-tabs `"ShaderViews"`: `"RECORD"`, `"DISASSEMBLY"`, `"BINDINGS"`, `"RAW BYTES"`, `"LIVE"`. Includes `"Open named engine shaders"` (`systems/render/shaderprogramdb`), `"Inspect selected asset"`, referencing mesh filter (`"##FindShaderMesh"` / `"##ShaderMesh"`), `"Fit"`, `"Retry native preview"`, and native GPU draw count (`"Native GPU draws: %zu / %zu"`).
- **Textures (`sub_7FF7B500B1B0`, Page `4`):** Left `"TextureList"` (`"%zu textures"`), right `"TexturePreview"` (`"{} x {}"`, `"{}, {} mips"`, `"Export DDS"`).
- **Models (`sub_7FF7B5018080`, Page `5`):** Left `"ModelList"` (`"%zu MeshSet resources"`), right `"ModelPreview"` (`"{} / LOD {}"`, `"{} vertices, {} triangles, {} sections"`, `"Fit (F)"`).
- **Levels & Sublevels (`sub_7FF7B502D950`, Page `6`):** Filter `"##LevelFilter"` (`"Filter level paths"`), `"LevelList"` (`"%zu containers"`), `"LevelPreview"` (`"Fit (F)"`). Note: `"Highest-detail meshes. Shift-click to add a level to the scene."`.
- **InitFS Editor (`sub_7FF7B5031650`, Page `8`):** `"Reload archive"`, filter `"##InitFsFilter"` (`"Filter embedded files"`), `"InitFsFiles"` list, details (`"{} bytes / {}"`).
- **Lua Scripts (`sub_7FF7B5035030`, Page `9`):** Filter `"##ScriptFilter"`, `"ScriptAssets"` (`"%zu scripts"`), `"Metadata link warnings"`, `"Linked EBX metadata"`, `"Open properties"`, `"Export .lua"`, `"##LuaSource"`.
- **Audio and Video (`sub_7FF7B5053040`, Page `10`):** Filter `"##MediaFilter"`, `"MediaAssets"` (`"VIDEO  "` / `"AUDIO  "` prefixes), `"MediaDetails"`.

### 3.3 Cosmetics (`sub_7FF7B506EA80`, Page `7`) [D]

Top segmented selector `"CosmeticWorkspace"` with three sub-tabs:

1. **`NEW COSMETIC`:**
   - If asset DB is missing: `"ASSET DATABASE REQUIRED"` / `"Connect your installed Skate build to browse cosmetic templates."` + `"OPEN SETUP"`.
   - If cosmetics not indexed: `"INDEX INSTALLED COSMETICS"` button.
   - Split view:
     - **Left (`"CosmeticBrowser"`):** Search `"##CosmeticFilter"` (`"Search name, type or path"`), type combo `"##CosmeticType"` (`"All types"`, searchable via `"##CosmeticTypeSearch"`), sort combo `"##CosmeticSort"` (`"Name: A to Z"`), `"CosmeticList"` (`"%zu / %zu cosmetics"`).
     - **Right (`sub_7FF7B506C530`):**
       - Top preview `"CosmeticModelViewport"`: `"Fit (F)"`, `"%zu vertices / %zu triangles"`, checkbox `"Show player model"`, `"Material notes"`, plus placement overlays (`"Sticker position"`, `"Tattoo region"`, `"Mole region"`).
       - Bottom authoring tabs `"CosmeticEditorTabs"` (`"CosmeticAuthoring"`):
         - `"Textures"`, `"Mesh"`, `"Shaders"`, `"VFX"`, `"Deformation"` (`sub_7FF7B50A78D0`: `"Simulate"`, `"Pause"`, `"Reset"`, `"Test motion"`, `"Player collision"`, `"Wind"`, `"Body variation"` / `"Amount"` slider), `"Appearance"`, `"Visibility"`, `"Thumbnail"`, `"Details"`.
       - `"Create cosmetic"` (`sub_7FF7B5073250`) creates a new cloned cosmetic item in the project.

2. **`PROJECT ITEMS` (`sub_7FF7B50710D0`):**
   - Header `"PROJECT COSMETICS"`.
   - Lists editable cosmetics in the current project with `"Delete"`, `"Rename"` (opens `"Rename custom cosmetic"` modal `sub_7FF7B5071EE0`), and `"Duplicate"` (opens `"Duplicate custom cosmetic"` modal `sub_7FF7B50706E0`).
   - `"Gameplay / material routing"` section: `"Sumo Bounce gameplay effect##Project"`, `"Apply Gameplay Effects"`, `"Repair Material Routing"`.

3. **`NATIVE COSTUME` (`sub_7FF7B50B7CA0`):**
   - `"NATIVE COSTUME PACKAGE"` importer for `recipe.json`, `mesh.res`, `chunks/<guid>.chunk`, and `textures/<category>/...`.
   - `"Package folder"` input `"##NativeCostumePackage"` + `"Choose##NativeCostume"`, `"VALIDATE & ADD TO PROJECT"`, `"Cancel##NativeCostume"`.

### 3.4 Mods (`sub_7FF7B50BCD10`, Page `11`) [D]

Three vertical sections:

1. **`LOAD ORDER`:**
   - Toolbar: `"ADD .FBMOD"` (`*.fbmod`), `"REMOVE"`, `"MOVE UP"`, `"MOVE DOWN"`, `"CHECK CONFLICTS"`.
   - Multi-select bar (`"ModsSelection"`): `"Select all"`, `"Clear selection"`, `"%zu selected"`, `"Enable selected"`, `"Disable selected"`.
   - Table `"ModsTable"` inside `"ModList"` with columns: `"On"` (checkbox `"##enabled"`), `"Order"`, `"Mod"`, `"Author"`, `"Version"`.

2. **`CONFLICT RESOLUTION`:**
   - Summary: `"%zu overlaps: %td merged, %td identical, %td selected, %td using load order, %td blocked."`
   - Filter `"##ConflictFilter"` (`"Search resources or mod names"`) + `"Reset choices"` button.
   - Table `"ConflictTable"` inside `"ConflictList"` with columns: `"Resource"`, `"Resolution"` (`"Auto merge"`, `"Identical"`, `"Selected mod"`, `"Blocked"`, `"Load order"`), `"Use"` (`"##Winner"` combo: `"Load order (last enabled mod)"` or specific mod).
   - Collapsible `"Warnings (%zu)"`. Blocks build if any overlap is `"Blocked"`.

3. **`BUILD & DEPLOY`:**
   - `"Staging folder"` input `"##ModStaging"` (512 chars).
   - `"Mod folder (installed as Mods/<name>)"` input `"##ModFolder"` (65 chars; validated 1–64 chars `[A-Za-z0-9 _.-]`, not starting with `.`).
   - Buttons: `"BUILD PATCH"`, `"BUILD & DEPLOY"`, `"DEPLOY LAST BUILD"` (`"%zu bundles  /  %zu resources staged"`), `"UNDO LAST DEPLOY"`.

### 3.5 Custom Maps (`sub_7FF7B50C4930`, Page `12`) [D]

Two-pane layout:

- **Left (`"MapWorkflow"` / `"MapWorkflowColumn"`):**
  - `"BUILD A MAP"` header.
  - `"Blender scene"` input `"##MapSource"` + `"BROWSE"` (`*.blend;*.fbx`).
  - `"Map name"` input `"##MapName"`.
  - Primary action: `"BUILD & INSTALL"` (or `"CANCEL"` with elapsed timer `"%.0f s  -  progress is in the bar at the bottom"`), note `"Installs as Mods/%s. Skate should be closed."`.
  - Collapsible `"Options"`:
    - `"Time of day"` (`"##TimeOfDay"`): `"Morning"`, `"Noon"`, `"Afternoon"`, `"Evening"`, `"Night"`.
    - `"Streaming"` (`"##Streaming"`): `"Automatic (big maps stream)"`, `"Off (load the whole map)"`, `"On"`.
    - `"Chunk size"` (`"##CellSize"`): `"200 m (default)"`, `"100 m"`, `"50 m (least hitching)"`.
    - `"Chunk load distance"` (`"##CellLoadDistance"`).
    - `"Detail levels (LODs)"` checkbox.
    - `"Include my enabled mods"` checkbox (`"%zu enabled"`).
    - `"Pause map picture"` (`"##PauseMap"`): `"Flat"`, `"3D with shadows"`.
    - `"Map ID"` (`"##MapSlug"`): lowercase letters, digits, single underscores, up to 30 chars.

- **Right (`"MapBuildLogPanel"`):**
  - `"BUILD LOG"` header with `"COPY"` and `"CLEAR"` buttons.
  - `"MapBuildLog"` output, `"Details"` (`"Built: %zu triangles, %zu collision pieces, %zu streamed bundles"`), `"BuildWarnings"` (`"%zu build notes"`), and `"Installed at %s"`.

### 3.6 Project (`sub_7FF7B50D1630`, Page `15`) [D]

- **`PROJECT DETAILS`:** Displays filename (e.g. `"UNTITLED.FBPROJECT"`), `"UNSAVED CHANGES"` badge, buttons `"NEW"`, `"OPEN"` (`*.fbproject`), `"SAVE"`, `"SAVE AS"`, `"EXPORT .FBMOD"`, `"TEST & LAUNCH  /  CTRL+T"`.
- **`MOD METADATA`:** Inputs `"Title"`, `"Author"`, `"Version"`.
- **`COSMETICS`:** `"ProjectCosmetics"` list with `"Delete selected cosmetics"`, `"Delete"`, `"Rename"`, `"Duplicate"`, and `"Clean unused cosmetic assets..."`.
- **`MODIFIED RESOURCES`:** `"ProjectResources"` list (`"%zu resources in this project"`) + `"ProjectResourceDetails"` showing `Kind`, `Payload` bytes, `Bundles`, `Resource type`, `Resource ID`, `Added`, `Marker`, `"Export payload"`, `"Import EBX"`, `"Remove from project"`.

### 3.7 Settings (`sub_7FF7B50D8DE0`, Page `16`) [D]

Two sections:

- **Configuration (`"SetupConfiguration"`):**
  - `"SKATE INSTALLATION"`: `"Game folder"` input (`"##SetupGame"`) + `"CHOOSE"`, `"CONNECT / INDEX ASSETS"` / `"INDEXING ASSETS..."`, `"LAUNCH RESKATE"`.
  - `"BLENDER AUTHORING TOOLS"`: `"Blender executable"` input (`"##Blender"`) + `"CHOOSE##Blender"` (`blender.exe`), `"INSTALL / UPDATE SKATE MAP ADD-ON"` / `"INSTALLING ADD-ON..."`.
  - `"STUDIO PREFERENCES"`: `"SAVE SETTINGS"`.
- **Background Activity (`"SetupActivity"`):**
  - `"BACKGROUND ACTIVITY"`: Lists active/recent jobs (`I/O` or `CPU`, `Queued`/`Running`/`Completed`/`Cancelled`/`Failed`). Full table view available on Page `17` (`sub_7FF7B50D8BB0`: columns `Name`, `Lane`, `Status`, `Progress`, `Detail`).

---

## 4. Quiet UX Improvements (Clone Target Additions) [I]

Per `agents\OUTLINE.md` Section 2C, the C++ clone preserves this exact layout while adding non-intrusive workflow improvements:
- **Direct Donor Selection:** Right-clicking a cosmetic-compatible asset node in the **Assets** tab offers **"Use this as a donor"**, routing directly into the **Cosmetics** (`NEW COSMETIC`) workflow with that item selected.
