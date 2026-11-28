# Job SA3: shared navmesh budget for follow and combat (scaling stage A3) (2026-11-28)

This worktree is `grok/job-sync` (b2cc1e9, sync10). Read `SCALE_DESIGN.md` (copied here), section 6 (a) **A3**. TK added full tick-profile buckets, and the `path` bucket is small now (1.8 ms at 579 bots). But that measurement is with few parties following: A3 is about **walking on, and parties actually following** (followers re-pathing every tick toward a moving leader, combat positioning `combatSpot`/`moveToward`, chase).

Build:
- `bots.PATH_BUDGET_MS` (default 0, meaning off, in `settings/bots.lua.example`): one per-tick budget shared by every navmesh query a bot makes (`PathTo`, `FindPath`, `findClosestValidPoint`, `raycast`), in follow, combat, wander and the route walker. The existing route-search budget in `bots.h` (2 ms, 8 plans) stays and counts toward it.
- Over budget, a bot keeps its current path (or steps straight toward the goal when it's close and in line of sight) and queries next tick. Followers re-path only when the leader has moved more than a few yalms since their last path, or every N seconds. Combat spots are recomputed only when the target moves.
- A `navq` tick-profile bucket (queries per tick and ms), and a once-a-minute `bots: path budget: <q> queries, <n> deferred`.
- With the setting at 0, nothing changes.

Write `JOB_SA3_NOTES.md` (each query site, file:line, the change, how to measure on the test server).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result (the soak is at about 230 ms per tick with ~580 bots; the target is 1,000 to 5,000 bots online).
- Read the server code you change behaviour around in `/home/cocien/src/server-grokbuild/src` (read only).
