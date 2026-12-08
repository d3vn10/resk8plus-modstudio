# Golden exports

Capture export test expectations directly in the original ReSkate Studio.exe.

- EBX: Assets > EBX assets > globals/dingo/globalgraphicsqualitychangedevent > Export raw.
- RES and PNG: Assets > Resources > _examples/rendering/easc_refenv/textures/frostbite/easc_refasset_frostbite_logo_color > Export raw / Export PNG.
- PNG: local reference in D:/Pictures/skate wiki/easc_refasset_frostbite_logo_color.png (59648 bytes).

Captured with Studio SHA-256 5de39075492cfe41d2bdc3ff7fe8b2cb4bb085830f0a2d691875450074378d86.

The extraction test compares the EBX and RES bytes and checks the encoded and decoded sizes of a TOC chunk and a bundle-local chunk against the reference CLI. Configure CMake with `-DRESKATE_GOLDEN_GAME_ROOT=<matching-game-root>` to register `studio_golden_extract`.

The same setting registers `sdk_golden_texture`. It resolves the logo's texture EBX to its RES by resource ID, decodes the linked chunk, and compares sampled pixels with the reference PNG.

Set `-DRESKATE_GOLDEN_COMPACT_GAME_ROOT=<older-game-root>` to register `sdk_golden_compact_layout`. Run `ctest --test-dir <build-dir> -R sdk_golden_compact_layout --output-on-failure` after building `sdk_toc_test`. The check reads the installation's base `Data/layout.toc` and requires the SDK to classify it as legacy compact.

`single-ebx.fbproject` is a reference Studio v2 project from head 625200. It replaces the Cargo Baggy pants mesh EBX with an edited 8,840-byte payload. Set `RESKATE_GOLDEN_REFERENCE_CLI` alongside `RESKATE_GOLDEN_GAME_ROOT` to run `studio_golden_fbmod_export`. The test exports the project, compiles it with the reference CLI, and compares the extracted patch EBX with the bytes in the fixture.
