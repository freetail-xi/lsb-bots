# Job TK7: the 'checks' and 'mob' tick buckets at 1,000 bots (2026-11-28)

This worktree is `grok/job-sync` (sync16 plus the guide and WS). On the test server at about 1,000 bots online (TICK_PROFILE on, QUIET_ZONES on, PATH_BUDGET_MS 4) the tick averages about 70 ms. Two think pieces grew as the bot count rose:
- **checks:** 3.6 ms at 579 bots, 6.2–6.6 at 1,000 (sync13), 7.1 to 8.9 (sync14/15). It's now the largest think sub-bucket.
- **mob:** 4.5 at 579, 8.1–9.8 at 1,000.

1. Find what's inside the `checks` span (`bot_ai.cpp`, the tickprof `Checks` span) and the `mob` walks that still run per bot. Look for per-bot work that scales with the zone's population (other bots, players, mobs), repeated settings reads (`settingOr`, `settings::get`) per bot per tick, string building, map lookups by name, and anything TK3/TK4's per-zone snapshot and indexes could serve instead.
2. Make them cheap, with the same behaviour: cache settings per tick, use the per-zone snapshot, the hot mob list and the real-player-by-zone index, and use early returns.
3. Add finer sub-buckets inside `checks` to the minute line, so the next soak shows what's left.
4. Write `JOB_TK7_NOTES.md`: each cost (file:line, estimated ms at 1,000 bots), the fix, and the new buckets.

## Rules
- The house rules in `.cursor/rules/grok-house.mdc` apply. Compile with the `build_worktree` tool and run the self-review before you finish.
- Work only in this worktree. No behaviour change a player could see beyond a second of timing.
