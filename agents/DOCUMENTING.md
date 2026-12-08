## Living Project Documentation

Start each chat by checking the [shared chat work log](SESSION_WORK.md). Keep the project state files up to date so new chats can start with current context.

### Chat work tracking

- Before starting a task, read the work log in the primary checkout (the first entry in `git worktree list --porcelain`). All linked worktrees use that copy. Compare the task and affected files or subsystem against every `In progress` entry. If another chat owns overlapping work, tell the user which chat owns it and leave that scope to it. Apply the same check before expanding your scope.
- Serialize each check and log update with an exclusive file handle on `session-work.lock` inside the absolute directory from `git rev-parse --path-format=absolute --git-common-dir`. In PowerShell, use `[System.IO.File]::Open()` with `OpenOrCreate`, `ReadWrite`, and `FileShare.None`. Retry if another chat holds the handle. Reread the log while holding it, save the update, and dispose of the handle in `finally`. Keep the lock file in place and release the handle before doing task work.
- If the scope is free, add an `In progress` row before beginning. Include the task, affected files or subsystem, start time in UTC, and the starting chat's exact ID, host when available, and title. In Codex, use `CODEX_THREAD_ID` when available and confirm it with `read_thread`. Reuse your own open entry when resuming. If you cannot establish your chat reference, tell the user before taking ownership.
- Verify other `In progress` entries by looking up the current owner by chat ID and host. If a chat cannot be found or verified, notify the user in the current chat with the task, recorded reference, and whether the lookup returned no match or failed. For older handoff notes that explicitly say work has started without a chat reference, report the missing reference. Keep the affected scope reserved and ask the user to resolve ownership before taking over. An archived or idle chat can still own unfinished work.
- Record any interruption or remaining work in the entry and keep it `In progress`. For a user-authorized handoff, record the new owner's exact chat reference and preserve the starting chat reference. Check overlaps against the current owner's chat after a handoff.
- After delivering the full scope and running the applicable checks, update the same row to `Completed`. Record the completion time and a brief verification result or deliverable link. Preserve the starting chat reference and keep completed rows for lookup. Update `STATE.md` and `TODO.md` when project status or backlog items change.

### Project state files

1. **`STATE.md` (Current Context & Handoff)**
- **Read:** At the start of every session to understand recent changes and active work.
- **Update:** Whenever a task/PR wraps up or when asked to generate a handoff. Keep under 600 words. Include:
- **Completed & Merged:** Recent features, modified files, and key functions/endpoints added.
- **Gotchas & Pitfalls:** Edge cases, library quirks, or failed approaches so future threads do not repeat them.
- **Active Blockers / Immediate Next Step:** What is currently in progress or queued immediately next.
2. **`TODO.md` (Master Task Backlog)**
- **Read:** Before starting new work or proposing next steps.
- **Update:** Check off completed items (`- [x]`), add newly discovered bugs/tasks (`- [ ]`), and re-prioritize remaining work whenever features are completed or scope changes.
3. **`STRUCTURE.md` (Codebase Map)**
- **Read:** Before searching for files or planning where new code belongs.
- **Update:** Whenever files, modules, or major functions are created, renamed, moved, or deleted. Maintain a clean directory tree with a one-line description of what each file/module does and its primary exports/responsibilities.

### Maintenance Rules

- Update only the files affected by your changes; do not rewrite unchanged sections unnecessarily.
- Keep entries concise and technical—reference exact file paths, function names, and variable names.
- Before ending a thread or after finishing a major task, proactively offer or output updated sections for `STATE.md`, `TODO.md`, and `STRUCTURE.md`.
