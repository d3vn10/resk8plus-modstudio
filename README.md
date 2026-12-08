# resk8plus-modstudio

A Windows tool for making mods for ReSkate. The goal is one C++20 executable that opens a desktop workspace when launched without arguments and provides terminal commands for automation and diagnostics. Both entry points will use the same Frostbite asset, authoring, and deployment code.

## Current status

The Windows build produces `ReSkateStudio.exe`. Launching it without arguments opens the workspace window. The CLI can read and extract raw Frostbite assets. See [project state](agents/STATE.md).

## Build and run

Run these commands from an x64 Visual Studio Developer PowerShell with MSVC, the Windows SDK, CMake 3.24 or later, and Ninja available.

```powershell
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
.\build\src\app\ReSkateStudio.exe
```

To enable compressed CAS blocks using zlib, LZ4, and dictionary-free Zstandard, install their development packages and configure with `-DRESKATE_ENABLE_CAS_CODECS=ON`. For a standalone Windows executable, use the vcpkg static-library triplet with the dynamic MSVC runtime.

```powershell
vcpkg install zlib:x64-windows-static-md lz4:x64-windows-static-md zstd:x64-windows-static-md
cmake -S . -B build-codecs -G Ninja -DRESKATE_ENABLE_CAS_CODECS=ON `
    "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
    -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
cmake --build build-codecs
```

For a CLI invocation that waits and reports the executable's exit code in interactive PowerShell:

```powershell
$studio = Start-Process .\build\src\app\ReSkateStudio.exe -ArgumentList '--help' -NoNewWindow -Wait -PassThru
$studio.ExitCode
```

Help returns exit code `2` to match the reference CLI's usage convention.

## Browse assets in the desktop app

Choose **Open game folder** and select the installation directory containing `Data/layout.toc`, or use **File → Open Skate.exe…**. The workspace loads the base game and any available Patch layer in the background. Use the search box and kind selector to narrow the tree, then select an asset to see its archive name, kind, and encoded size.

The desktop and CLI share an asset cache in `%LOCALAPPDATA%\ReSkateModStudio\AssetCache`. Each snapshot is associated with a `Skate.exe` SHA-256, an installation path, and its base or patched asset inputs. The first open builds the snapshot. Changes to TOC, superbundle, or CAS files trigger a rescan, and swapping only `Skate.exe` can reuse the existing snapshot when the installed asset files match. Use **File → Clear asset cache…** to remove the saved snapshots for all builds.

The **Properties** section shows EBX instances and field values for assets with embedded reflection. It reads the active project replacement when one exists and refreshes when the asset is reverted. Choose **Export raw…** to save the selected EBX, resource, or chunk as a decompressed binary file.

Select a reflected `NewWaveAsset` or `LocalizedWaveAsset`, then open **Audio** to play, pause, or stop its first decodable clip. The inspector supports standard EA SPS and the wrapped mono XAS format used by Skate. Place the Windows [vgmstream CLI distribution](https://github.com/vgmstream/vgmstream/releases) in `Native/Audio` beside Studio, or set `RESKATE_VGMSTREAM_DIR` to the extracted distribution when configuring CMake.

Select an EBX asset and choose **Import EBX…** to replace its payload. **Edited only** shows assets with replacements, **Export raw…** saves the current replacement, and **Revert asset** restores the installed payload. Use **File → Save project as** to keep replacements between sessions.

For a saved project with EBX, RES, or chunk resources, choose **File → Export FBMOD…**. The CLI accepts the same project with `ReSkateStudio export-fbmod <game-root> <input.fbproject> <output.fbmod>`. Use the matching persistent-catalog game installation. Chunk superbundle export supports `win32/items`.

## Extract and verify assets

`ReSkateStudio assets <game-root|Skate.exe> [--patch] [--types]` loads the index and reports superbundle, bundle, EBX, resource, and chunk counts. Use `--types` to build the EBX type index used by the desktop.

- `ReSkateStudio asset-cache list` lists the distinct cached executable hashes.
- `ReSkateStudio asset-cache status <game-root|Skate.exe> [--patch]` checks the selected installation and reports `detail=metadata` or `detail=types` on a hit. Use `--patch` to check the desktop's snapshot.
- `ReSkateStudio asset-cache clear` clears saved snapshots for all builds.

`ReSkateStudio find-name <game-root> <substring> [limit]` searches base-game EBX and resource names in index order. The substring is case-sensitive, and asset names are stored lowercase. The default limit is 100. Each result includes its kind and full name, followed by a `matches=` count.

```powershell
.\build\src\app\ReSkateStudio.exe extract "G:/ReSkatePlus" ebx globals/dingo/globalgraphicsqualitychangedevent event.ebx | Out-Host
.\build\src\app\ReSkateStudio.exe ebx "G:/ReSkatePlus" globals/dingo/globalgraphicsqualitychangedevent | Out-Host
.\build\src\app\ReSkateStudio.exe initfs-info "G:/ReSkatePlus" | Out-Host
.\build\src\app\ReSkateStudio.exe ebx-values "G:/ReSkatePlus" globals/dingo/globalgraphicsqualitychangedevent | Out-Host
```

Use `ebx` or `res` with the full asset name, or `chunk` with a hyphenated GUID. Add `--patch` to include the optional Patch layer. The `read` command takes the same arguments without the output path and prints the encoded and decoded sizes.

`initfs-info <game-root>` reports the base InitFS entry count and total payload size. Add `--list` to print each entry's size in bytes and archive path.

`initfs-replace <game-root> <entry> <input> <output> [<entry> <input> ...]` exports a standalone InitFS archive with one or more existing entries replaced. Use exact archive paths from `initfs-info --list` and supply a new output filename.

The default CTest suite includes a synthetic extraction test. To also compare against the checked-in Studio exports, configure the build with the matching game installation:

```powershell
cmake -S . -B build -DRESKATE_GOLDEN_GAME_ROOT="G:/ReSkatePlus"
ctest --test-dir build -R studio_golden_extract --output-on-failure
```

## Implementation roadmap

See [Project Tracker](page://page_d77d875ab9dc819191d8d1444159d84b) in ChatGPT.

## Reference research

- [Studio internals](research/INTERNALS.md) covers archive access, asset decoding, rendering, authoring, and deployment.
- [Installed Studio binary](research/STUDIO_BINARY.md) records the REA and IDA evidence for asset indexing, map-package validation, and patch ownership markers.
- [Studio interface](research/INTERFACE.md) maps the reference workflows, panels, and navigation.
- [CLI specification](research/CLI_SPEC.md) lists commands and identifies which behaviors still need verification.
- [Engineering outline](agents/OUTLINE.md) and [testing strategy](agents/TESTING.md) describe the architecture and golden-reference workflow in more detail.
