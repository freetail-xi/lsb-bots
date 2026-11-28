# JOB_MSA notes

Conflicts were resolved in place. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched.

1. `bots.h` includes: kept `<algorithm>` (SA, `std::max` in the profile) and `<array>` (HEAD, the city and cohort tables).
2. `bots.h` `charsPosOk`: one declaration. The comment is the float(7,3) column limit, |v| <= 9999.999, which fails the UPDATE.
3. `bot_ai.cpp` `moveToSpot`: `followStep` (path span, `FollowPath`, then `repairPosition`). Dropped `scrubPosition`.
4. `bot_ai.cpp` `wander` while already following: `followStep`, not `FollowPath` plus `scrubPosition`.
5. `bot_ai.cpp` `wander` outside town: profiled `RoamAround`, then `followStep` when a roam starts.
6. `bot_ai.cpp` `wander` town stroll: profiled `PathAround`, then `followStep` when a stroll starts.
7. `bot_ai.cpp` `keepRange`: `followStep` instead of `FollowPath` plus `scrubPosition`.
8. `bot_ai.cpp` `moveToward`: `followStep` instead of `FollowPath` plus `scrubPosition`.
9. `bot_ai.cpp` `keepPosition` acceptance: `charsPosOk`, with the comment that the ±100000 walk check is not enough for a saved y.
10. `bot_ai.cpp` `keepPosition` home: a synthesized (zeroed) home is refused, and the home still has to pass `charsPosOk`.
11. `bot_ai.cpp` after `keepPosition`: kept `repairPosition` (navmesh, then last settled, home last, `UPDATE_POS`). Dropped the old `noteZoneLoop` copy; HEAD's `noteZoneLoop` earlier in the file stays.
12. `bot_world.cpp` `placeAt`: a column failure logs `noteSavePosition` and returns; an origin still logs the no-real-spot warning; the UPDATE is under `BotDbTimer`. The name lookup is timed too.
13. `bot_world.cpp` `placeAtHome`: read the pool row, refuse with `noteSavePosition` when `charsPosOk` fails, and time both statements. The SQL `BETWEEN` filter is not a second guard.
14. `bot_move.cpp` `settle` bad ground height, first hunk: the sampled y is written and then `repairPosition` (`ground`). Not the inline mesh/home y picker, and not a second log.
15. `bot_move.cpp` `settle` bad ground height, second hunk: same resolution. The early `repairPosition` when `loc.p` is already bad still returns, so one repair per settle.
16. `bot_module.cpp` origin home: refuse with `noteSavePosition` (`home`), not `noteBadPosition`. The three writes are each under `BotDbTimer`, and the in-memory home point is still updated.
17. `bot_gear.cpp` `ensurePlan`: `SELECT subjob, start_job` under `BotDbTimer`. `start_job` is still read when `subjob` is null.

Also, not a conflict hunk: removed the second `charsPosOk` definition (the one beside `noteSavePosition`). The definition next to `repairPosition` is the one. Removed `scrubPosition`; a live `loc.p` is repaired only by `repairPosition`, which logs `bad position <x,y,z> from <source>` once per source. Save refusals (`placeAt`, `placeAtHome`, `home`, `handoff`, and a step that is not taken) log `bad position x y z in zone from caller` once per hour. `handoff` still calls `keepPosition` and, only when the result is still illegal, `noteSavePosition`; it does not write twice.
