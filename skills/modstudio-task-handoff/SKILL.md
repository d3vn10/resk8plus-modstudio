---
name: modstudio-task-handoff
description: Use in resk8plus-modstudio when asked to pick and implement an unclaimed TODO.md task or to clean up session artifacts and update STATE.md.
---

# ModStudio task and handoff

1. **Read the current state.** From the repository root, read `agents/STATE.md` first, then `agents/TODO.md`. Read `agents/DOCUMENTING.md` for ownership and `agents/STRUCTURE.md` before locating code. Inspect `git status --short` to establish which changes already exist. Load other `agents/` notes only as needed. For a cleanup-only request, use `agents/COMMANDS.md` and start at step 5 after checking the current state.
2. **Choose and claim.** Scan open items across every phase in `agents/OUTLINE.md` when root `outline.md` is absent. Treat phases as parallel workstreams. Rank TODO items by what they unblock and what current source, fixtures, and prerequisites let you verify. Read the primary checkout's `agents/SESSION_WORK.md` using the first entry from `git worktree list --porcelain`. Check both task and subsystem overlap across all active rows, including malformed rows and claims noted in STATE. Confirm chat IDs and hosts with `read_thread`. An idle or archived chat can still own work. Report missing references or failed lookups and leave the scope reserved. If a UI, game fixture, or prerequisite blocks an item, take a testable backend slice or pivot to another free item. Keep the parent checkbox open for any work the slice does not deliver.
3. **Implement against evidence.** Record an `In progress` row under the shared lock before editing. Inspect actual source and verified notes. Reuse the existing SDK and normal CLI entry points, preserve existing caller behavior, and keep provisional candidates labeled. Use the repository CLI for ModStudio operations. Put temporary helper scripts or harnesses in `scripts/`. Skip `build/` in searches unless diagnosing build or test output or cleaning known session output.
4. **Verify.** Use the repo test runner or harness with finite timeouts. Cover a specific regression with an existing fixture or a targeted addition, then run the applicable Release CTest suite. Distinguish synthetic coverage, installed-game golden checks, and live/UI verification. Capture results before deleting outputs. If MSVC's configure probe fails with C1902 while compiling with debug PDB flags, retry the Release build with `-DCMAKE_TRY_COMPILE_CONFIGURATION=Release`. On Windows, wait for CLI subprocesses and check exit codes. Use the repo's launch conventions in `agents/STATE.md`.
5. **Clean up on request.** Identify only scratch files, build output, dumps, and logs created in this session. Before recursive Windows removal, resolve each exact target, verify it is inside the intended workspace, and check tracking and reparse points. Use PowerShell `Remove-Item -LiteralPath` and verify each target is gone. Preserve tracked sources, fixtures, research, and pre-existing working-tree changes. A dirty worktree can be the expected result of concurrent chats.
6. **Update the handoff.** Reread the latest notes before editing so concurrent contributions survive. Check off verified deliverables in TODO, leave remaining work open, and update STRUCTURE when file or module responsibilities change. Keep STATE strictly under 600 words and retain these exact headings:

   - Completed & Merged
   - Architecture & Data Flow Changes
   - Gotchas & Pitfalls (Do Not Repeat)
   - Current Status & Next Steps

   Record the verified scope, exact test results, real blockers, and the immediate next item. Distinguish working-tree changes from merged changes. Under the shared lock, update the original claim to `Completed` with UTC completion time and evidence, or leave it `In progress` with the remaining work. Verify the entire edited row, STATE word count, file cleanup, and `git diff --check`.

## Shared work log

Find the lock with `git rev-parse --path-format=absolute --git-common-dir`. Follow `agents/DOCUMENTING.md`: open `session-work.lock` exclusively with `FileShare.None`, reread and update the log under that handle, dispose it in `finally`, and keep the lock file. Use bounded retries for contention. If the sandbox blocks write access to an existing lock, try opening it with `Open`, `Read`, and `FileShare.None`. Proceed only if that same lock is held exclusively. Keep the handle for the log update only.

Record task and affected scope, UTC start, exact starting chat ID from `CODEX_THREAD_ID` when available, verified host and title, and current evidence. Preserve these fields on completion. When using PowerShell regex replacement, use braced group references or a match evaluator so a timestamp starting with digits cannot consume a group reference.

## Scope example

When the live launcher check already had an owner and mixed Frosty serialization was reserved, the session took batch InitFS replacement. The SDK rebuilds one plaintext or encrypted archive, and the CLI keeps the original argument order with extra entry/input pairs after the output. Fixtures verified multiple edits, empty payloads, duplicate and missing names, and exact CLI output. The installed-game golden check covered extraction. Project persistence, patch compilation, and interactive validation remained open.

## Response style

- Lead with the next action in progress updates and the verified outcome in the final reply. Use numbered steps for multi-step work, specific time estimates when supportable, and brief updates when state changes. If the referenced `i-have-adhd` skill is missing, apply the style rules in AGENTS directly.
- Write short, active sentences. Keep related details together. Skip greetings, closers, repeated conclusions, tangents, semicolons, and colon-led explanations. Use blank lines before Markdown lists and link directly to touched files.
- In the final reply, state what shipped, what passed, and what is open. For cleanup, list every deleted directory, loose file, or revert and say which handoff notes changed or were already current.
