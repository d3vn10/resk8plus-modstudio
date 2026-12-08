# AGENTS.md

## Session Start (Read First)

1. Read `agents/STATE.md` for current build status, verified findings, and active blockers.
2. Read `agents/TODO.md` for the immediate task queue.
3. Open other `agents/*.md` files only when needed for the current task (see index below).

## Output Style (i-have-adhd)

Shape every response for a reader with ADHD. Follow the rules imported below in full: lead with the next action, number multi-step work, restate state across turns, suppress tangents, give specific time estimates, make wins visible, and cut all preamble and closers.
@./skills/i-have-adhd/SKILL.md

## Scope & Guardrails

- Use this repository’s CLI commands for ModStudio operations. Use the test runner or test harness for tests.
- Run any command or test that could loop indefinitely with a finite timeout.
- Check actual source files and verified notes before proposing changes—do not guess or theory-craft.
- Ignore `build/` directories (`build/`, `build/resolution/`, `build/resolution-codecs/`, `build/verify-embedded/`) unless debugging compiler, linker, or test output.
- Keep temporary test harnesses and helper scripts in `scripts/`, never mixed into `src/`.
- Do not discard provisional candidates or offsets solely because live runtime testing is not ready yet; tag status clearly instead.

## Roadmap & Execution Rule (`outline.md`)

1. **Treat phases as workstream groups, not strict sequential gates.** Do not walk Phases 1–9 linearly and stop at the first unfinished or blocked checkbox.
2. **Scan across all phases for unblocked work.** At the start of a task or session, inspect open `[ ]` items across *all* phases and pick concrete work you can actually build right now (e.g., standalone parsers, data structures, CLI/backend logic, tests, or modular components).
3. **Never halt on missing UI/pages or external steps.** If a feature needs a page, tab, UI control, or manual action that does not exist yet:
   - Build the underlying logic, data model, parser, or pure helper behind a clean interface/stub first, **or**
   - Immediately pivot to the next unblocked branch/item across any phase.
4. **Mark blockers clearly without stalling.** When an item genuinely requires user action, missing files, or an unbuilt prerequisite, briefly note what is needed and move straight to actionable work—do not end the turn waiting for permission to continue.

## `agents/` Reference Index (Load On Demand)

- `agents/GLOSSARY.md` — Project terms, shorthand, and definitions when a word could be ambiguous.
- `agents/STATE.md` — Current milestone, working vs. stub components, verified facts.
- `agents/TODO.md` — Active checklist and next implementation target.
- `agents/STRUCTURE.md` — Repo layout, target boundaries, and where files belong.
- `agents/OUTLINE.md` — Architecture and pipeline overview across modules.
- `agents/COMMANDS.md` — Build, test, and CLI commands.
- `agents/TESTING.md` — Test suites, fixtures, and verification workflows.
- `agents/DOCUMENTING.md` — Rules for updating `research/INTERNALS.md` and session notes.
- `agents/SESSION_WORK.md` — Active session scratchpad and handoff log.
