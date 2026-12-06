# Codebase map

```text
cmake/
  ThirdParty.cmake       Optional platform dependencies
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
      ebx.hpp            RIFF EBX chunk inspection, root type lookup, and property description APIs
      sdk.hpp            Game layout, binary TOC, asset index, and extraction APIs
    src/
      ebx.cpp            RIFF framing, embedded reflection, and bounded instance and boxed property decoding
      extract.cpp        Inline bundle indexing and optional EBX type scan, CAS lookup, and raw/Oodle decoding
      layout.cpp         Bounded DbObject reader and base/patch manifest discovery
      sdk.cpp            Build profile selection and asset manager entry point
      toc.cpp            Binary TOC tables, bundle names, and chunk locations
  modding/
    include/reskate/modding/
      modding.hpp        Modding service APIs
      project.hpp        EBX project model with v1/v2 reading and v2 writing
    src/
      modding.cpp        Preliminary modding service implementations
      project.cpp        Bounded EBX project reader and atomic writer
  studio/
    include/reskate/studio/
      asset_browser.hpp  Asset browser entries, filters, and folder tree
      workspace.hpp      Desktop workspace entry point
    src/
      asset_browser.cpp  Name, kind, and edited-only filters and counted folder construction
      workspace.cpp      Background indexing and inspection, asset type filtering, lazy asset tree, and EBX projects
  app/
    src/
      main.cpp           Unified desktop and CLI entry point
tests/
  CMakeLists.txt         CTest registration
  asset_browser.cpp      Asset browser filter, ordering, and folder-count checks
  cli_entry.cmake        CLI launch, output, and exit-code checks
  cli_extract.cmake      Synthetic asset counts, extraction, patch, and truncation checks
  ebx_project.cpp        Project round trips, failed saves, and EBX property and boxed-value checks
  golden/                Reference raw EBX and RES exports
  golden_extract.cmake   Real-game index counts, raw extraction, and RIFF EBX chunk descriptor checks
  sdk_toc.cpp            Catalog and TOC fixtures, plus asset index precedence checks
```
