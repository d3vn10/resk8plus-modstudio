# Golden exports

Capture export test expectations directly in the original ReSkate Studio.exe.

- EBX: Assets > EBX assets > globals/dingo/globalgraphicsqualitychangedevent > Export raw.
- RES and PNG: Assets > Resources > _examples/rendering/easc_refenv/textures/frostbite/easc_refasset_frostbite_logo_color > Export raw / Export PNG.
- PNG: local reference in D:/Pictures/skate wiki/easc_refasset_frostbite_logo_color.png (59648 bytes).

Captured with Studio SHA-256 5de39075492cfe41d2bdc3ff7fe8b2cb4bb085830f0a2d691875450074378d86.

The extraction test compares the EBX and RES bytes and checks the encoded and decoded sizes of a TOC chunk and a bundle-local chunk against the reference CLI. Configure CMake with `-DRESKATE_GOLDEN_GAME_ROOT=<matching-game-root>` to register `studio_golden_extract`.
