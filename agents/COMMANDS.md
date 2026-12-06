## Session Cleanup & Handoff Protocol

**Trigger Phrase:** When the user says **"cleanup and update state"** (or similar), execute the following steps in order without needing extra instructions:

1. **Workspace & Temp File Cleanup**

   - Identify and remove temporary scratch scripts, test dumps, debug logs, or unused leftover files created during the current session (do not delete tracked source files, fixtures, or `@research\` docs).
   - Ensure the working tree only contains clean, intended changes.
   - List every deleted or reverted file in your response so the user can verify.

2. **Update Living Documentation**

   - **`STRUCTURE.md`:** Update the directory tree and 1-line module descriptions for any files added, moved, renamed, or deleted.
   - **`TODO.md`:** Mark completed tasks `- [x]`, add newly discovered bugs or follow-ups `- [ ]`, and reorder priorities if needed.
   - **`STATE.md`:** Rewrite/update `STATE.md` (strictly under 600 words, pruning outdated info) with these exact sections:
     1. **Completed & Merged:** Features implemented, files modified, and key functions/endpoints added.
     2. **Architecture & Data Flow Changes:** Updates to schemas, state management, file paths, or component interactions.
     3. **Gotchas & Pitfalls (Do Not Repeat):** Edge cases, bugs hit, library quirks, or failed approaches and why.
     4. **Current Status & Next Steps:** Anything broken, half-finished, or queued next.

3. **Final Verification**

   - Confirm cleanup is complete and summarize what changed across `STATE.md`, `TODO.md`, and `STRUCTURE.md` so the user can close the thread safely.
