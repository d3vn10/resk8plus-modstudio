# Dear ImGui workspace preview

Build this directory as a standalone Windows project from an x64 MSVC developer shell.

```powershell
cmake -S src/studio/imgui -B build/imgui-preview -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/imgui-preview
& ./build/imgui-preview/ReSkateStudioPreview.exe
```

CMake fetches Dear ImGui v1.91.9b. For offline builds, pass
`-DFETCHCONTENT_SOURCE_DIR_DEAR_IMGUI=<path-to-the-complete-v1.91.9b-source>`.

`preview.cpp` owns the Win32 window and DX11 frame lifecycle. `shell.cpp`
renders the disconnected workspace based on the approved 1180 × 700 Assets
mockup. Navigation, inspector tabs, the File menu, and dismissal of the cache
confirmation are interactive. The preview has no session or game data and
does not run the displayed game, project, archive, mod, or scene commands.

The next integration step is to give the shell view-facing state and commands
from the existing workspace. The separate preview renderer makes no changes
to the production application or the DX12 mesh viewport.
