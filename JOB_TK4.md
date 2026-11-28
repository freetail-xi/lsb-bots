# Job TK4: 'body' grows faster than the bot count; 'activity' the fastest (2026-11-28)

This worktree is `grok/job-sync` (3029ea1). Scaling measurements on the test server (sync12, TICK_PROFILE on, QUIET_ZONES on):

| Online | Tick avg | body | activity | checks | combat | lead |
| --- | --- | --- | --- | --- | --- | --- |
| 579 | 81 | 44 | ~2 | 3.9 | 1.7 | 1.7 |
| 800 | 103 | 55–61 | 4.5–5.6 | 3.0–3.6 | 2.0 | 1.6–2.0 |
| 1000 | 143–148 | 86–93 | 6.5–11.3 | 3.6–3.9 | 2.6–2.8 | 2.6–2.7 |

Body roughly doubled from 579 to 1000 bots (1.7× the bots), and 'activity' grew about 5×. That is the shape of per-bot work over all bots (O(n²)): a loop over `gOnline`/`online_`, the pool, recruits, outings, camps or parties inside a per-bot think. The target is 3,000–5,000 bots.

1. Find every per-bot loop over all bots (or all recruits, outings, camps, parties, pool rows) in `think` and the activity code: `chooseActivity`, the weights, `pickSoloCamp`/`freeSoloCamp`, `partiesCamping`, `campBlocked`, `errandBusy`, the seek and meet code, `missionBot`, `recruitByLeader`/`recruitNamed`, `noteLoopPair`, Harem/cohort scans, fishing and craft spot picks. The 'body' remainder is also part of this, so look outside the named buckets too.
2. Replace them with per-tick indexes (built once per tick: by zone, by charId, by camp, by party) or with lookups by id. Same behaviour.
3. Add an `activity` sub-breakdown (roll, camp pick, spot pick, errand checks) to the minute line.
4. Write `JOB_TK4_NOTES.md`: each O(n²) site (file:line, cost estimate at 1,000 and 3,000 bots), the fix, and the new buckets.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.**
- Never launch the game client. You can't compile here; the manager compiles and will send you errors. No behaviour change a player could see beyond a second of timing.
- Never keep a `const char*` into a `std::string` that can be freed, and never keep an entity pointer across ticks.
