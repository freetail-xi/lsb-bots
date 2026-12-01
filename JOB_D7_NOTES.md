# Job D7 notes

Zero-behaviour cleanup of the route and movement copies named in the job. Editable files were `bot_route.cpp`, `bot_route.h`, `bot_move.cpp`, `bot_town.cpp`, plus the `snapToMesh` declaration in `bots.h` (the helper is called from three of those files). No settings, no server sources.

`build_worktree` compiled this worktree. The client timed out before it could return the status line; the build log has no `error:` and no `undefined reference`. It compiled `bot_move.cpp`, `bot_route.cpp`, and `bot_town.cpp` (33 bot objects in that log) and linked `xi_map`. The build script then restored the server tree's bots module, which it does only after `cmake --build` returns.

## Findings

Done:

- **8.** The six search-chain walks (`chainLandsByWarp`, `chainHasWarp`, `chainHasService`, `chainSpentTicket`, `chainHasKind`, `chainRode`) share `linkOn` / `walkChain` / `forEachLink`. `chainLandsByWarp` still checks only the hop that entered the goal. `chainHasService` is still one pass over Ride and Exit. `chainRode`'s second walk still looks at the parent node, including the start node.
- **9.** The hop-reset copies go through `resetHop` / `advanceHop`. Each call site passes the subset it used to clear. `announced`, `refusals`, and `backing` still clear at every one of those sites.
- **10.** `routeToZone` and `doFallback` share `restOfTrip`. A closed trip still fails with "no path" before `fb.rest` is set. `routeToZone` still logs the gap reason `"no path"`. `doFallback` still passes its own reason. The instant line is still `walk fallback instant {} -> {} (rest of trip, {}s)`.
- **11.** `considerWarps` and `nearerWarp` share `crystalsIn`, `homeLink`, and `guideLink`. The two ranking rules stayed put (see parameters).
- **12.** `noteWarp` and both `runWarp` camp logs share `logWarpPaid`. The three strings are unchanged: `warps by home point {} to {} for {} gil`, `warps by survival guide to {} for {} gil`, and `casts {}` with `warp II` or `warp`. Gil is still `before - now` when `before >= now`, else 0. The camp spell log still ignores gil.
- **16.** The five snaps share `snapToMesh`. The differences are `MeshSnapOpt` flags (below).
- **39.** The `routeFree` comment now says it calls `travel()` only for a bot already standing in a past zone.
- **40.** The `routeToZone` comment now says party, free-time, and citizen trips do not finish the rest of the trip with travel, except a follow to a real player, and that other trips can take one instant hop when `MOVE_FALLBACK_SECONDS` is on.

Skipped, because they are not the copies this job lists. Left as they were:

- **1.** Pso'Xja crystal row `{10, 1, 82}` still names zone 10. That is a data bug, not a duplicate.
- **7, 13, 14, 15, 17–38, 41,** and the CPU items **2–6.** Other duplicates, unused fields, and simplifications. Finding 41's stale comment is in `bot_move.cpp`, and the job only asked for the `routeFree` and `routeToZone` comments.
- `chainOf` was not one of the six walks. A bad index or a node past the search width makes it return an empty plan, and it inserts stay-rental hops. The six walks skip a bad link and abort only when the node is past the width.
- `lineStandPoint` was not one of the five snaps. It still projects onto the bot's floor after `lineMeshPoint`.
- The deck-wait clear, `finishShipDrop` / `dropShipGap`, and the single `backing` clear are different field sets from the nine hop resets, so they were not folded in.

## Lines

`git diff --numstat` against the worktree base:

| File | Added | Removed |
| --- | ---: | ---: |
| bot_route.cpp | 282 | 359 |
| bot_move.cpp | 60 | 21 |
| bots.h | 34 | 0 |
| bot_town.cpp | 13 | 10 |
| bot_route.h | 5 | 3 |
| **Total** | **394** | **393** |

## Differences kept as parameters

Hop clears (`HopClear`). `advanceHop` always steps `at` forward by one and does not zero it.

| Call | Clears |
| --- | --- |
| `installHops` | `at`, mesh, search, touch, warp. Ride run stays. The started clock is still set after the clear, and only when it was empty. |
| `replan` | all six, after `hops.clear()`, then the "route replanned" line |
| `dropPaidPlan` | all six, after `noteUnboardedRide` and `hops.clear()`. Started, dock approach, ride count, replanned, and had-failure still clear after that. |
| `adoptLine` | mesh only. `at` stays. |
| `installEscape` and the escape landing | `at`, mesh, search. Touch, warp, and ride stay. |
| Ride or exit arrival | ride run, after the "lands in" line has read `ride.boarded` |
| Chocobo or outpost arrival | warp and ride, after `noteServiceLand` |
| Home, guide, or spell arrival | warp, after `noteWarp`. A fallback warp still drops the plan and searches again without advancing. |
| Zone-line arrival | announced, refusals, backing only |

Mesh snaps (`MeshSnapOpt`). A null mesh still returns the caller's point. `flat` is XZ distance. `limitY` false skips the floor gap. `acceptValid` false still queries a point the mesh already accepts. `checkIn` / `checkOut` are `charsPosOk` on the source and on the mesh point. `keepRotation` copies the source facing.

| Caller | Flat limit | Floor | Other |
| --- | --- | --- | --- |
| `bot_move.cpp` `snapPoint` | 5 (`kSnapWithin`), 3D | 4 | chars-column on both sides, keep facing, return a point the mesh already accepts |
| `ringAround` | 5, 3D | 4, against `spot.y` (the ring only moves x and z, so that is the centre's y) | no chars-column check on the input; output is checked; keep facing; query only when the slot is not already valid |
| `guideStand` | `kCrowd - 1`, XZ | 8 | chars-column both sides, keep facing |
| `lineMeshPoint` | `kLineRange` (40), XZ | `kMeshGap` (8) | chars-column both sides, keep facing |
| town `snapPoint` | `kSnap` (8), 3D | none | no chars-column check, keep the mesh point's facing, always query |

Warp choice. `considerWarps` still picks the crystal with the shorter walk, and the cheaper crystal when the walks are equal (`cost >= bestGil` keeps the one already chosen). `nearerWarp` still picks the cheapest crystal only (`pay >= cost` keeps the first). `nearerWarp`'s guide loop still calls `guidePos` once per destination.

## Left unchanged on purpose

- Finding 1, the Pso'Xja crystal row that names zone 10.
- Town snap does not treat an already-valid row as done, does not reject on height, and does not run `charsPosOk`.
- `ringAround` does not run `charsPosOk` on the slot it is about to snap.
- `nearerWarp` does not use walk time as a tie-break. `considerWarps` does.

## Self-review

Bugbot on the uncommitted diff, with instructions to look for behaviour changes in the hop resets, chain walks, rest-of-trip path, warp logs, and snaps: no bugs.

bot-reviewer on the same diff: no issues. It checked the same control flow and the house-rule traps (dangling reference, missing include, `optional` compared with `nullptr`, a local named `stand`, an entity pointer held across a tick, a stale settings cache, a bot leaving a real player's party).

Nothing from either review needed a code change, so the tree was not rebuilt after the reviews.
