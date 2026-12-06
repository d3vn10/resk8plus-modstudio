# ReSkate Studio (C++ Clone) — Lean Testing & Golden-Reference Strategy

> **Philosophy:** Keep testing fast, cheap, and high-signal. Don't build a bloated test suite that slows down every commit—instead, use **golden-reference exports** from the real `ReSkate Studio.exe` as a tripwire, and only run deeper diagnostic checks when a tripwire fails.

---

## 1. The Golden-Reference Tripwire (Run Always — Fast)

Capture a small, fixed set of reference inputs and outputs generated **once** by the original `ReSkate Studio.exe` (and `reskate_cli.exe` once analyzed), stored in `tests/golden/` (git-ignored if large, or tracked via LFS/local path).

### Recommended Golden Corpus (5–7 Small Fixtures)
1. **Asset Decode / Raw Export:**
   - 1 standard EBX asset (e.g., an `own_*` cosmetic item) → exported raw EBX + decoded JSON/property snapshot.
   - 1 texture asset → exported DDS / PNG.
   - 1 MeshSet asset → exported mesh/vertex/section summary.
2. **Cosmetic Creation (`create_cosmetic`):**
   - 1 known donor + 1 test texture → resulting modified EBX, `ReSkateMat1_…` alias entries, and bundle-ref table delta.
3. **Project & FBMOD Export:**
   - 1 small `.fbproject` (`RSPROJT1`) → exported `.fbmod` (`FROSTY\0\x01`).
4. **Patch Build (`ModCompiler::build`):**
   - 1–2 small `.fbmod`s → generated `Patch/` output (`layout.toc`, superbundle TOC, CAS archive, `initfs_win32`).
5. **CLI Parity (once `reskate_cli.exe` is analyzed):**
   - 2–3 core CLI commands → exit codes + stdout/output file match.

### How the Tripwire Works
- Run our `.exe` (via CLI mode) on the exact same inputs and compare against `tests/golden/`:
  - **File size sanity check:** Catches sudden bloat (e.g., a 5 MB unexpected jump from broken compression, duplicate payloads, or unstripped padding) immediately.
  - **Byte-for-byte or canonical hash check:**
    - For deterministic outputs (raw EBX, decoded MeshSet/Texture, uncompressed payloads), require an **exact byte match**.
    - For outputs with non-deterministic fields (timestamps, newly generated GUIDs/keys if not seeded), support a **fixed-seed test mode** (`--test-seed` or deterministic clock in test builds) so even `.fbmod` and `Patch/` outputs can be compared byte-for-byte.
- **Cost:** Running these 5–7 checks takes a few seconds and immediately tells you *"we didn't break anything."*

---

## 2. Drill-Down Diagnostics (Run Only When a Tripwire Fails)

When a golden-reference comparison fails (size mismatch, unreadable output, or byte divergence), don't guess—drop down one level to isolate *where* the pipeline diverged:

1. **Container / Header Check (TOC, FBMOD, `.fbproject`):**
   - Parse our own output back through our reader (round-trip check). If our reader can't read what our writer just wrote, the bug is in serialization/bounds/endianness.
   - Diff header fields (magic, version, counts, offsets, flags) against the golden file's header.
2. **Compression / CAS Block Check:**
   - Decompress every CAS block in both the golden file and our output, then compare the **uncompressed** payloads.
   - This instantly separates *"we wrote the wrong asset data"* from *"our zlib/LZ4/Zstd/Oodle framing or dictionary is wrong"* (which is the #1 cause of sudden multi-MB file bloat or unreadable files).
3. **EBX / Bundle Section Check:**
   - Compare string tables, `EBXD`/`EFIX`/`EBXX`/`REFL` chunk sizes, and resource tables (`ebx`/`res`/`chunk` counts) side-by-side against the golden export.

---

## 3. Minimal Guardrails (Non-Golden)

Keep only a handful of tiny unit tests for logic that doesn't need game files on disk:
- **Parser bounds & malformed input:** Truncated TOC/CAS/EBX buffers must return clean errors, never crash or allocate gigabytes.
- **Conflict resolution rules:** Load-order precedence, `Blocked` overlap rejection, and automatic cosmetic/bundle merging.
- **Transactional deploy safety:** Staging marker checks, symlink/junction refusal, and undo receipt restoration in a temp directory (never touching a real game install).

---

## 4. Workflow Rules for the Claude Session

- **After finishing any export/write feature:** Generate its golden fixture from `ReSkate Studio.exe` (or verify against an existing one) and add it to the fast tripwire script.
- **Before wrapping up a milestone:** Run the tripwire script. If all golden checks pass, stop—no need to write extra redundant tests.
- **On any tripwire failure:** Use the Section 2 drill-down (round-trip read → uncompressed payload diff → header/section diff) to pinpoint the exact layer before patching code.
