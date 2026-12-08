# Codebase map

```text
cmake/
  ThirdParty.cmake       Optional platform and CAS codec dependencies
scripts/
  Test-ReSkateMods.ps1    Verifies, stages, and enables a batch of test mods before opening the launcher
  Find-CasZstdDictionary.ps1  Matches a flagged CAS frame's dictionary ID against candidate files
src/
  core/
    include/reskate/core/
      async.hpp          Worker queue, task progress, and cancellation
      cache.hpp          Local cache paths
      cli.hpp            Command registration and dispatch
      status.hpp         Status and Result types
    src/
      async.cpp          Worker execution and UI completion, including cancelled tasks
      cache.cpp          Cache path implementation
      cli.cpp            CLI dispatch and usage
  sdk/
    include/reskate/sdk/
      ebx.hpp            RIFF EBX inspection, root type lookup, texture ResourceRef lookup, and property descriptions
      initfs.hpp         InitFS archive read and single or batch replacement APIs
      sdk.hpp            Game layout, binary TOC, asset index, and extraction APIs
      texture.hpp        BGRA preview model and installed texture decode API
      mesh.hpp           Rigid MeshSet geometry types and selected LOD decode API
    src/
      ebx.cpp            RIFF framing, partition identity, shared instance resolution, and reflected property decoding
      extract.cpp        Installed asset lookup by name, resource ID, or chunk GUID, plus indexing and CAS decoding
      dbobject.*         Bounded DbObject decoder shared by layout and InitFS
      initfs.cpp         Archive parsing, entry replacement, and AES-CBC transforms
      layout.cpp         Base and patch manifest discovery
      sdk.cpp            Skate.exe SHA-256 fingerprint, manifest layout selection, and asset manager entry point
      texture.cpp        Extended Skate texture header parsing, mip selection, and BGRA decoding
      mesh.cpp           Rigid MeshSet LOD metadata, positions, and triangle-list decoding
      toc.cpp            Binary TOC tables, bundle names, and chunk locations
  modding/
    include/reskate/modding/
      modding.hpp        Modding service APIs
      project.hpp        Project model, project and FBMOD I/O APIs, and overlap resolution preview
    src/
      deploy.cpp         Copies a staged Patch and atomically publishes a new launcher mod directory
      modding.cpp        InitFS archive export and patch staging, plus preliminary modding services
      project.cpp        Bounded EBX project reader and atomic writer
  studio/
    imgui/               Standalone Dear ImGui preview with a Win32/DX11 host and disconnected workspace views
    include/reskate/studio/
      asset_browser.hpp  Asset browser entries, filters, and folder tree
      workspace.hpp      Desktop workspace entry point
    src/
      asset_browser.cpp  Name, kind, and edited-only filters and counted folder construction
      mesh_viewport.cpp  Reusable Win32 DX12 mesh viewport, flat shading, and camera controls
      workspace.cpp      Native workspace tabs, cancelable asset inspection, and modding workflows
  app/
    src/
      main.cpp           Unified desktop and CLI entry point, including batch InitFS export and patch staging
tests/
  CMakeLists.txt         CTest registration
  asset_browser.cpp      Asset browser filter, ordering, and folder-count checks
  cli_entry.cmake        CLI launch, output, and exit-code checks
  cli_deploy.cmake       First-time patch publication and rejected deployment cases
  cli_extract.cmake      Synthetic asset counts, extraction, patch, and truncation checks
  ebx_project.cpp        Project round trips, failed saves, and REFL/RFL2 and boxed-value checks
  golden/                Reference raw EBX and RES exports and a single-EBX project
  fbmod_export.cmake     Reference CLI acceptance, compilation, and staged EBX comparison
  golden_extract.cmake   Real-game InitFS inventory and staging, index counts, raw extraction, and RIFF EBX checks
  sdk_toc.cpp            Build fingerprint, catalog and TOC fixtures, and asset index precedence checks
  texture.cpp            Installed logo EBX-to-RES lookup, texture decode, and reference pixel checks
  golden_mesh.cmake      Shipped rail MeshSet counts by LOD and invalid LOD rejection
third_party/
  bcdec/bcdec.h          Vendored block-compressed texture decoder
```
