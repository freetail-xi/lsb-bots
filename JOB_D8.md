# Job D8: dedupe (bots.h (tickprof only), bot_module.cpp)

**Files you may edit:** bots.h (tickprof only), bot_module.cpp

## Items
- tickprof::Ms and Totals have 39 hand-written fields each plus a 39-case switch (bots.h:235-494): an array indexed by Part. The minute log line text must stay byte-identical (MO.md).
- bot_module.cpp: the tank/healer/support fold written 4×; the starter-walk teardown written 5× in tick(); handoff() re-implements recruitKeep and applyRecruit (MO.md).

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

**Deliverable:** `JOB_D8_NOTES.md`, covering:
- each finding done or skipped (with why);
- lines removed vs added;
- any differences between copies you kept as parameters;
- anything that looked like a bug, left unchanged;
- a "Self-review" section.
