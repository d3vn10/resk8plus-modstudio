## Living Project Documentation

You are responsible for keeping the three root state files up to date so new threads can start with full context and minimal token overhead:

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
