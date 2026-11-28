# JOB_SA3 notes

Shared navmesh budget for follow and combat, scaling stage A3. `settings/bots.lua` was not touched. Nothing was committed. The game client was not launched. The server tree was not edited, so a `FindPath` that `FollowPath` starts on its own at a chunk boundary is not wrapped. That is called out under the path sites.

`PATH_BUDGET_MS` defaults to 0 (`settings/bots.lua.example` line 50, read by `pathBudgetMs` at `bots.h` line 68). While it is 0, a query is not refused, a follower still repaths when the goal moves, a combat spot is still worked out every call, and the once-a-minute path-budget line is not printed. The only added work on that path is a bool check. A clock is read only while the budget is on, or while `TICK_PROFILE` is on so the `navq` bucket can be filled.

The route-search cap is unchanged: 8 plans and 2 ms (`movePlansPerTick` / `movePlanMs`, `bots.h` lines 1034 and 1042). While the shared budget is on, that search's wall time counts toward it and is not a navmesh query.

## Budget

`pathbudget::begin` runs at the start of the module tick. `allow` is false once this tick's queries, plus a route search still in progress, have used `PATH_BUDGET_MS`. While a bot is in think or settle, that bot's refusals count as one deferral for the tick. The bot keeps the path it already has. If it has none, and the goal is within 12 yalms and a line-of-sight ray is clear, it steps straight and asks again next tick. After the budget is spent only eight of those rays run. A goal farther than that, or a close step with no ray left, waits.

A deferred follow does not store a new "last path", so the next tick asks again (`moveToward` reports `deferred`, and the follow memo is stamped only when `queried`). A route walk's one-query-a-second clock is stamped only after a query actually runs (`noteMesh`). With the budget off, that stamp is the same tick the query runs, which is the old clock. A close straight step's line-of-sight ray is not free: after the budget is spent, eight of those rays may still run this tick (`pathbudget::kStraightRays`). The rest wait.

`validPosition` is a point test, not a search, and is not charged.

## Query sites

| Site | Change while the budget is on |
| --- | --- |
| `PathTo` / `PathAround` in `pathNear` (`bot_ai.cpp` lines 885–891) | One `FindPath`. Over budget, the call is skipped so the path already being walked is not cleared. A miss still snaps with `findClosestValidPoint` (`bot_ai.cpp` line 903) |
| `moveAlongSurface` in `stepSafely` (`bot_ai.cpp` lines 928–936) | Charged. Over budget, straight step instead of the surface move |
| `findClosestValidPoint` in `stepSafely` (`bot_ai.cpp` line 959) | Charged. Over budget, straight step |
| `moveToSpot` (`bot_ai.cpp` lines 987–1003) | Uses `pathNear`. A defer keeps the current path, or steps straight when there is none |
| `moveToward` | Same, for follow, combat chase, the route walker, and the other callers. A defer sets `deferred` and does not set `queried` |
| Regroup snap in `follow` | `findClosestValidPoint` after the warp. Required: it runs when the budget is spent, and the time counts. A fresh warp is not left off the mesh |
| `repairPosition` | `findClosestValidPoint` still runs when the budget is spent, and the time counts, but only when `loc.p` is not a valid `chars` position. A straight step of a good point does not add this query |
| Field `RoamAround` | `FindPath` via a random path. A defer does not push `nextWander`, so the next tick tries again |
| Town `PathAround` | Same query. The sit-or-emote roll runs only when a stroll is not already waiting on the budget. A defer retries that stroll next tick and does not stand, sit, or emote again |
| `groundBelow` rays | `xiMesh::rayIntersect`, up to 13 rays for one floor sample. `settle` always samples (a repair). The time counts. A skip is not stored as `settledAt` |
| `groundNearest` | `xiMesh::query`, up to 4 probes. Same repair. This is the multi-floor ray `settle` uses while `PATH_GUARD` is on |
| `snapPoint` | `findClosestValidPoint`. A defer makes `guardWalk` return Later and keep the walk (`snapWait`), so the next tick retries without a new start or a strike reset. `asideStep` still waits one tick and tries again. Callers keep moving; they do not treat Later as a give-up |
| `ringAround` | `findClosestValidPoint` for an off-mesh ring slot. Empty means deferred. With the budget off it is never empty. `guardWalk` returns Later. A craft stand leaves `placed` clear and tries next tick |
| `navRay` | The straight-step line of sight. After the budget is spent, eight rays a tick may still run and the time counts. Further close steps wait. Same eye height as `canSee` (2 yalms) |
| `guideStand` | `findClosestValidPoint`. A defer is not "no guide": the detour and the warp menu keep walking toward the NPC and ask again. A real miss still calls `missGuide` |
| `lineMeshPoint` and the floor probe in `lineStandPoint` | `findClosestValidPoint`. A defer does not set `meshSet` and does not replan: the bot keeps walking toward the line origin and the next tick asks again |
| `spotNear` | `findRandomPosition`, up to 8 tries. A stored placement (login, camp, trip, activity, citizen, home) passes `required` and runs anyway. A deferred camp spread or cast shift returns `later` and is not kept as the anchor |
| Route search (`bot_route.cpp` lines 453, 699, 712, 773) | The 8-plan / 2 ms cap still refuses on its own and that refusal is not a deferred navmesh query. A spent shared budget refuses before a plan starts and counts as one defer. A search that starts is timed by `RouteCharge` and stops between expansions when the shared budget is spent, the same way it already stops on the 2 ms wall |

`FollowPath` (`followStep`, `bot_ai.cpp` line 858) walks the path already in hand and is not a new query. The server's `CPathFind::FollowPath` can call `FindPath` when a chunk ends or a roam leg ends (`pathfind.cpp` `TryRequestNextChunk` and `FinishedPath`). That call is inside the server tree and is not charged. Follow distances are one chunk. A long route walk can still query once at a chunk boundary.

## Follow and combat

Both apply only while `PATH_BUDGET_MS` is on. At 0 the old calls run.

A follower keeps its path until the leader has moved more than 4 yalms from the spot last pathed toward, or 2 seconds have passed. The clock is stamped only when a path query actually ran. That is `follow` and the two leader-position walks. Once the follower is within follow distance, the old path is cleared. A bot with no path still asks, subject to the budget.

A combat spot is kept until the target moves more than 2 yalms flat, turns, or the target, the tanking flag, the range (by more than 0.5), or this bot's flanker index or count changes. `fight` and `keepRange` both call `combatSpot`.

## What the test server should see

Once a minute, next to the tick line, only while the budget is on (`bot_module.cpp` lines 1060–1063):

`bots: path budget: <q> queries, <n> deferred`

`<q>` and `<n>` are totals for that minute, not per tick. `<n>` counts one deferral per bot per tick while that bot is in think or settle. A refusal with no current bot still counts per gate.

With `TICK_PROFILE` on, the profile tail gains `navq <queries per tick> q <ms per tick> ms` (`bot_module.cpp` line 1052). That bucket is the charged queries. Route-search time stays in `route` and is not added again as a query. The buckets still overlap: a `PathTo` is in `path` and in `navq`.

Measure with walking on and parties actually following, not only mission walks. Set `PATH_BUDGET_MS` above 0. 4 is a starting point: the route cap is 2 ms, so 4 leaves a couple of milliseconds for follow and combat after a search. `TICK_PROFILE` on. Watch the worst figure on `bots: tick` (the A3 bar is under 400 ms at about 543), the `navq` pair, and `deferred`. A deferred count that climbs while followers are standing still means the budget is below the queries those parties still need. Raise it, or the 4 yalm / 2 second follow hold is doing less than the log suggests.

With `PATH_BUDGET_MS` at 0, do not expect the path-budget line. Followers repath when the leader's goal moves, as before. The route cap is the only plan limit.

## Review fixes

- `guardWalk` defer was a give-up: fixed. A deferred ring or snap returns `WalkTake::Later`, keeps the walk (`snapWait`, no extra start, no strike reset), and callers keep moving toward the stand instead of `missGuide`, fallback, or replan.
- `settle` ground probe recorded an unsettled height: fixed. `groundBelow` and `groundNearest` bypass the budget (the time still counts), so a skipped sample is not stored in `settledAt`.
- Deferred `spotNear` placed bots on the anchor: fixed. Login, camp, trip, activity, citizen, and home placements pass `required`. A deferred camp spread or fishing shift returns `later` and is retried, not stored.
- Combat spot cache ignored a turn and a flanker change: fixed. The cache also misses when the target's rotation, the flanker count, or this bot's index changes.
- Town wander spammed sit, stand, and emote: fixed. The budget is checked before standing up, and a defer retries the chosen stroll without another sit or emote roll.
- Straight-step rays ignored the budget: fixed. After the budget is spent, eight line-of-sight rays a tick may still run; the rest wait. `repairPosition`'s required closest-point still runs only when the position is not a valid `chars` position, so a good straight step does not add that query.
- Follow memo refreshed without a query: fixed. `moveToward` reports `queried`, and the memo is stamped only then. `followerKeepsPath` drops the path once the follower is within follow distance, so `moveToward` can clear it.
- Warp snap could be skipped for good: fixed. The closest-point after `WarpTo` is required, same as the other position repairs.
- A deferred line or guide stand stopped the walker: fixed. `lineStandPoint` and `guideStand` keep the bot moving (`moveToward` the line origin or the NPC) instead of `stand`.
- The deferred count overstated skipped queries: fixed. While a bot is in think or settle, `allow` counts one refusal for that bot per tick. A refusal with no current bot still counts per gate.
