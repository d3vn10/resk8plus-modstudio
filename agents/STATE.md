# Current project state

## Completed & Merged

- MSVC/Ninja builds `ReSkateStudio.exe`. Assets supports indexing, filtering, raw export, EBX import, and revert.
- Head 625200 matched reference counts for assets, bundles, superbundles, and InitFS.
- All 185,301 base EBX roots resolved, including a shipped EBXS rail prefab.

## Architecture & Data Flow Changes

- InitFS batch edits preserve the header, encryption, and sibling fields. Desktop export runs on the I/O queue.

- Cosmetics stages EBX replacements on the I/O queue and verifies the installed partition GUID before updating the project and Assets overlay.

- Win32 supports per-installation projects, task/cache controls, InitFS browsing/export, ownable navigation, mod order, and Blender handoff.

- Indexing and extraction share Patch-first and TOC-first precedence.

- One cancelable task loads Details, Bytes, and Texture using active EBX replacements. Bytes shows up to 256 decoded bytes.
- `read_ebx_texture_resource` reads the reflected ResourceRef. `read_resource` resolves the RID Patch-first. `read_texture_preview` decodes the linked chunk to BGRA using bcdec.
- Build profiles pair the Skate.exe SHA-256 with the manifest catalog layout and supply verified InitFS keys.
- Project saves write a complete temporary file before replacing the destination. Validation reads the EBX GUID independently of reflection.
- Studio v2 preserves mixed records, added flags, superbundles, and links. Mixed FBMOD v6 supports `win32/items` chunks. All 12 staged head 625200 payloads matched after the 64-bit RES metadata length fix.

## Gotchas & Pitfalls (Do Not Repeat)

- Await Windows CLI calls with `Start-Process -NoNewWindow -Wait -PassThru`. Prefer G: builds for link space. The codec build uses `x64-windows-static-md` packages in `G:/reskate-modstudio-vcpkg`.
- If the MSVC configure probe hits C1902 with debug PDB flags, use `-DCMAKE_TRY_COMPILE_CONFIGURATION=Release`.
- Layout rejects linked Patch paths. Base-only mode skips Patch. External bundle discovery still needs a shipped sample.
- Texture chunks store array slices mip-major. The viewer shows the first slice or cube face at up to 2048 pixels per side. Volume textures are unsupported.
- `sdk_golden_compact_layout` passed on a fixture. Shipped verification needs a compact-catalog install.

## Current Status & Next Steps

- Assets → Mesh follows direct mesh EBX MeshSetResource links, including active replacements. It previews supported rigid and bind-pose skinned geometry with flat shading. On head 625200, CLI golden coverage compares all three rail LODs with direct RES reads and checks all six Cargo Baggy LODs. Desktop EBX and section selection checks, indirect links, authored materials, composite layouts, and animation remain open.

- On head 625200, the working-tree Texture tab displayed the metadata for the 2048 × 2048 BC3 Frostbite logo EBX. All nine codec-enabled Release tests passed. `sdk_golden_texture` verified the linked RES and reference PNG pixel samples. Texture import/export and full Details/Bytes checks remain open.

- Studio v3 persists InitFS edits and reads v1 and v2. On head 625200, `initfs-stage-project` matched direct staging across 134 entries after the original replacement file changed. The installed archive hash stayed unchanged. Live loading and desktop export verification remain open.

- `deploy-mod` publishes staged patches to new launcher mod directories. Eight codec-enabled Release checks passed, covering duplicate protection, junction rejection, and cleanup. Managed replacement, restore, and live verification remain open.

- `Find-CasZstdDictionary.ps1` passed synthetic match, mismatch, and truncation checks. Shipped validation needs a flagged block and candidate dictionary.

- Mods overlap checks compare v6 payloads and metadata. Owner choices reset on rescans and list changes. Seven Release checks passed. Desktop verification and compiler integration remain open.

- Installed-game cosmetics verification and new cosmetic creation remain open.

- Head 625200 offline merge matched staged EBX bytes. Blue-trim and pink Dickies each compiled to 12 resources, two bundles, and one TOC. Live merge awaits a second visible fixture. `Test-ReSkateMods.ps1` verified staging and backup.
- Active claims are listed in [SESSION_WORK.md](SESSION_WORK.md).
