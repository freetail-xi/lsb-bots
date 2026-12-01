# Job D2: dedupe (bot_pilot.cpp, bot_brain.cpp)

**Files you may edit:** bot_pilot.cpp, bot_brain.cpp

## Items
- The JSON reader copied in bot_pilot.cpp:81-360 and bot_brain.cpp:52-304 (CH.md, MO.md): keep one copy.
- The 3 JSON string escapers and the 3 hand-built model worker threads: share where it's behaviour-neutral (CH.md).
- The pilot's 300-line zone-name table vs zone_settings names (CH.md): only replace it if the produced names are byte-identical; otherwise note it and skip.

## Audit batch 3: duplicate-code cleanup (common rules)

Base: `grok/job-sync` at sync39 (5b54c90). Work only in this worktree. Several dedupe jobs run in parallel, each on its own files. **Only edit the files your job names**, plus small additive declarations in `bots.h` if you must share a helper across your own files.

**Findings:** the audit findings are in `/home/cocien/src/audit-2026-12-01/`:
- `A1.md`, `A2.md`: bot_ai;
- `MI.md`: missions;
- `RT.md`: routes;
- `MO.md`: module/core;
- `CH.md`: chat/pilot/linkshell;
- `CB.md`: combat/gear;
- `EC.md`: economy.

Read the entries your job lists before you start.

**Goal:** remove duplicated code with **zero behaviour change**. The same decisions, the same log lines (exact text), the same packets, the same DB queries.
- Merge copies into one helper.
- When two copies differ, keep the differences as parameters. Don't "fix" them silently. If a difference looks like a bug, note it in your notes and leave the behaviour as it is.

**Rules:**
- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` and follow it.
- **Untouchable:** never edit `settings/bots.lua`, the server sources, or core LSB. No new settings.
- **Scope:** don't move code between files beyond what your job names, and don't reformat unrelated code. Keep the diffs reviewable.
- **Build:** compile with `build_worktree` until BUILD OK. Then self-review twice (/review-bugbot and bot-reviewer), focusing on behaviour equivalence. Fix what they find and build again.

**Deliverable:** `JOB_D2_NOTES.md`, covering:
- each finding done or skipped (with why);
- lines removed vs added;
- any differences between copies you kept as parameters;
- anything that looked like a bug, left unchanged;
- a "Self-review" section.
