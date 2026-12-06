# Implementation backlog

- [x] Build the Windows executable with MSVC/CMake/Ninja and verify the desktop and CLI entry points.
- [x] Show scan status and connect cancellation and completion for desktop asset indexing.
- [ ] Integrate third-party dependencies as their features are implemented.
- [x] Read the base and optional patch layout manifests and recognize the persistent catalog layout.
- [x] Parse binary TOCs for the superbundles listed by each manifest.
- [ ] Validate compact catalog detection against a shipped legacy installation and add build fingerprints for compatibility profiles.
- [x] Read inline bundle regions, resolve CAS locations, and expose raw asset extraction through the CLI.
- [x] Add a standalone extraction regression test and optional real-game golden comparisons.
- [ ] Support external bundle regions and zlib, LZ4, and Zstd CAS blocks. Verify extraction on a shipped compact catalog.
- [x] Build the asset browser's filtered folder tree with recursive counts.
- [x] Enumerate effective EBX, RES, and chunk records and report counts through the `assets` CLI command.
- [x] Connect indexed assets to the workspace's Assets pane with search, kind filtering, and selection details.
- [x] Export raw bytes for the selected asset through the shared SDK reader.
- [x] Support session EBX import, raw export of edited payloads, revert, and the Edited only filter.
- [x] Smoke-test EBX import, edited export, revert, and Edited only in the desktop workspace.
- [x] Save and reopen EBX replacements through the File menu in version 2 EBX-only projects.
- [x] Open version 1 EBX replacement projects and save them as version 2.
- [ ] Add Frosty import and support additional project resource lists.
- [x] Share RIFF EBX chunk inspection across the SDK, CLI, and workspace import.
- [x] Decode embedded EBX reflection and inspect the active project replacement.
- [x] Decode boxed values using EBXX records and retain raw references when decoding fails.
- [ ] Read shared descriptor tables from encrypted InitFS and use them when embedded EBX descriptors are missing.
- [x] Populate EBX types from embedded reflection for type search and filtering.
- [ ] Use shared descriptors for type lookups on EBX without named reflection.
- [x] Recheck superbundle count parity and capture the reference asset totals in the real-game golden check.

See [Project Tracker](page://page_d77d875ab9dc819191d8d1444159d84b) in ChatGPT for the full roadmap.
