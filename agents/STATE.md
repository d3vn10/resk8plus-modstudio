# Current project state

The implementation is in the working tree on `main`.

## Completed & Merged

- The MSVC/Ninja build produces `src/app/ReSkateStudio.exe` under the build directory. `wWinMain` opens the workspace or dispatches CLI arguments.
- The Assets workspace indexes game folders, filters by name and kind, builds the tree on demand, and shows selection details. It exports raw EBX, RES, and chunks, and supports EBX import, revert, and Edited only.
- File → Open project reads v1 and v2 EBX replacement projects. Save project as writes v2 through the shared codec in `src/modding/src/project.cpp`.
- `sdk::inspect_ebx` validates RIFF framing and reports chunk tags, payload offsets, and sizes. The `ebx <game-root> <asset> [--patch]` CLI command uses it.

## Architecture & Data Flow Changes

- Layout and TOC readers preserve base and patch layers, handle persistent and legacy catalog locations, and decode plain and Huffman bundle names, inline ranges, and chunk removals. Indexing applies patch precedence.
- `FrostbiteAssetManager` indexes EBX, RES, and chunk records from metadata and resolves assets through inline bundle locations and CAS catalogs. The CLI exposes `assets`, `read`, and `extract`.
- The workspace keeps one project in memory per game folder. Project files preserve supported text fields, existing bundle lists, and replacement bytes. Save writes a complete temporary file before replacing the destination.
- Indexing, asset import/export, and project I/O use `TaskQueue`. A failed load preserves the previous index or project. Open project asks for a save through the status line when edits are pending.

## Gotchas & Pitfalls (Do Not Repeat)

- The Windows-subsystem CLI can be awaited in PowerShell with `Start-Process -NoNewWindow -Wait -PassThru`.
- The verification build and linker temp directory are under `G:/reskate-modstudio-state-build` because linking previously exhausted space on `C:`.
- Named extraction scans bundle metadata on demand. External regions and zlib/LZ4/Zstd CAS blocks remain pending. Legacy catalog coverage uses synthetic fixtures.
- The layout reader rejects linked patch directories and manifests, including junctions. Base-only reading skips Patch.

## Current Status & Next Steps

- The MSVC/Ninja rebuild passed all seven CTest checks, including the reference extraction and project checks. The golden index matched 24 superbundles, 6,056 bundles, and 429,284 assets on head 625200.
- Desktop scans use embedded EBX reflection for the All types dropdown, `*type` search, and selection details. Filtering uses installed asset types. A real-game SDK scan found 140,263 named roots out of 185,301 EBX assets in 27 seconds. The CLI count uses bundle metadata only.
- The desktop build displayed the new dropdown and opened the folder picker. Automation stopped at the picker. Interactive filtering, scan cancellation, and project save/open still need a fresh pass.
- The reference CLI accepted rewritten v1 and v2 EBX-only projects. The inspector and `ebx-values` decode embedded reflection and follow EBXX boxed-value records. Null boxes display as null, and unreadable or unsupported references retain their raw bytes.
- All seven CTest checks passed after the boxed-value change. Tests cover a scalar, an array, a null reference, and a truncated EBXX table using a modified copy of the golden fixture.
- Next, implement encrypted InitFS reading for shared EBX descriptors used by the property inspector and asset type scan. The reference CLI reads 134 entries from the installed InitFS. Frosty project import and additional resource lists remain open.
- See [Project Tracker](page://page_d77d875ab9dc819191d8d1444159d84b) for the roadmap.
