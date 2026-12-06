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

For a CLI invocation that waits and reports the executable's exit code in interactive PowerShell:

```powershell
$studio = Start-Process .\build\src\app\ReSkateStudio.exe -ArgumentList '--help' -NoNewWindow -Wait -PassThru
$studio.ExitCode
```

Help returns exit code `2` to match the reference CLI's usage convention.

## Browse assets in the desktop app

Choose **Open game folder** and select the installation directory containing `Data/layout.toc`. The workspace scans the base game and any available Patch layer in the background. Use the search box and kind selector to narrow the tree, then select an asset to see its archive name, kind, and encoded size.

The **Properties** section shows EBX instances and field values for assets with embedded reflection. It reads the active project replacement when one exists and refreshes when the asset is reverted. Choose **Export raw…** to save the selected EBX, resource, or chunk as a decompressed binary file.

Select an EBX asset and choose **Import EBX…** to replace its payload. **Edited only** shows assets with replacements, **Export raw…** saves the current replacement, and **Revert asset** restores the installed payload. Use **File → Save project as** to keep replacements between sessions.

## Extract and verify assets

`ReSkateStudio assets <game-root> [--patch]` scans archive metadata and reports superbundle, bundle, EBX, resource, and chunk counts.

```powershell
.\build\src\app\ReSkateStudio.exe extract "G:/ReSkatePlus" ebx globals/dingo/globalgraphicsqualitychangedevent event.ebx | Out-Host
.\build\src\app\ReSkateStudio.exe ebx "G:/ReSkatePlus" globals/dingo/globalgraphicsqualitychangedevent | Out-Host
.\build\src\app\ReSkateStudio.exe ebx-values "G:/ReSkatePlus" globals/dingo/globalgraphicsqualitychangedevent | Out-Host
```

Use `ebx` or `res` with the full asset name, or `chunk` with a hyphenated GUID. Add `--patch` to include the optional Patch layer. The `read` command takes the same arguments without the output path and prints the encoded and decoded sizes.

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
