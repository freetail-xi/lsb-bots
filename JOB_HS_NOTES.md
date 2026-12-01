# Job HS notes

## Cause

The walk out of Southern San d'Oria after a homepoint is a closed starter trip, then a closed solo trip. Each one detours to an unregistered home-point crystal, gives that leg up, snaps the zone line onto the street, gives the gate up, and `failRoute`s with `stuck`. Solo then stops as `no starting area` and the pair starts again a few minutes later.

Dec 1, from `/home/lsb/freetail/log/map-server.log`. Yayakiri, level 5, died in East Ronfaure at 15:04:51 and homepointed at 15:05:52:

- 15:05:53 `walks toward West Ronfaure to level`, then `walks to zone line z6e2`
- 15:06:36 `stuck going to a crystal in Southern San d'Oria at -87.2,1.0,-68.2` and, same timestamp, `snap zone line z6e2 to the mesh at -113.4,-0.2,-57.4`
- 15:07:06 `stuck going to starter … at -113.4,-0.2,-57.4`, then `route failed (starter): stuck`
- 15:07:52 solo toward East Ronfaure (`z6e0`), crystal stuck again at the west crystal `-87.2,1.0,-68.2`, snap `113.5,-0.2,-57.4`, gate stuck at 15:08:53, `route failed (solo): stuck`, `stops solo: no starting area`

That solo pair repeats at 15:11, 15:15 and 15:19. Rosara (level 7, homepoint 15:11:55, walking to East Ronfaure) does the same with the east crystal `43.2,2.0,-36.8` and gate snap `113.5,-0.2,-57.4` (crystal 15:12:30, gate 15:13:00). After a later death in West Ronfaure she uses the west crystal and `z6e2`. Yayakiri keeps the west crystal even when the gate is the east one.

What those coordinates are:

- `guardWalk` logs the fitted destination. `-87.2,1.0,-68.2` is ring slot 5 around Home Point #1 (`!pos -85.468, 1, -66.454`: slot 5, radius 2.5, 225°). `43.2,2.0,-36.8` is the same slot around Home Point #2 (`!pos 45, 2, -35`). The same bot keeps the same slot because the slot is `charId % 8`. The other top crystal spots in the job (Upper Jeuno, Windurst Woods) are the same kind of ring point.
- The gate points are the mesh snap of the zone-line origin. `z6e2` starts at about `y = -4` and snaps to `-113.4,-0.2,-57.4`. `z6e0` snaps to `113.5,-0.2,-57.4`. The snap is logged on the crystal give-up because that give-up returns the tick to the zone-line hop, which snaps once and calls `clearStuck`.

Timing. After that `clearStuck`, the gate line is 30 seconds later (Rosara 15:12:30 to 15:13:00, Yayakiri 15:08:22 to 15:08:53). `guardWalk` uses two 15-second windows and needs 5 yalms of progress in a window. Both windows failed that test, so the bot was standing. The first window has no previous foot, so `walkOn`'s backtrack clause is not what ended these timers. Yayakiri's first crystal (15:05:53 to 15:06:36, 43 seconds) is the same 30-second give-up with the clock starting late, which matches a nav query deferred until the next path budget. Later crystals in the loop are 30–31 seconds.

They never got inside talk range (6 yalms). Inside that range the detour talks and declines the menu. The log is `stuck going to a crystal`, so the leg was still `guardWalk`.

The stands are on the mesh. An offline Detour query of the test host's `Southern_San_dOria.nav`, `Upper_Jeuno.nav` and `Windurst_Woods.nav` put the ring points, the standard homepoint landings, and both gate snaps on the mesh, and `findPath` between those points completed. The zone-line origins fail the small `validPosition` check and snap to the logged street points. So this loop is a bot that does not gain 5 yalms, with a path that exists, followed by a closed trip that fails and is retried.

`walkOn` (sync36) can still raise the crystal-stuck rate on walks that are actually moving: the hour counts go from 5.1 before sync36 to 25–41 after, on short windows with a login rush. It does not account for these 30-second stands. `guardWalk` was left as it is.

The retry loop is the closed-trip rule from sync37. Starter and solo call `failRoute` on `stuck` instead of the old instant hop. Solo's `goToSpot` then returns false while the field zone is loaded, and `runSolo` logged that as `no starting area`.

`a home point` stucks (the warp walk in `runWarp`) are a different leg. This job's lines are `a crystal`.

## What changed

`bot_route.cpp`

- `missCrystal` (`bot_route.cpp:3098`) remembers a home-point index in `gCrystalMiss` (`bot_route.cpp:349`), the same process-wide set `missGuide` uses for a guide. The detour calls it when `guardWalk` gives the crystal up (`bot_route.cpp:3280`). `chooseTouch` skips that index (`bot_route.cpp:3041`). One log line, `skips home point N in <zone>`, the first time that index is stored.
- `leaveAfterStuck` (`bot_route.cpp:3782`) counts `stuck` failures of a starter or solo walk in the same city. The first still `failRoute`s. The second calls the existing `travel()` to `walk.goal` / `walk.goalAt` (the starter yank's call) and logs `leaves <city> for <zone> (stuck)`. A different zone, a non-city, or any other failure reason clears the streak. The streak is also cleared when a zone line is crossed (`bot_route.cpp:7432`), when `travelHop` zones (`bot_route.cpp:3686`), and on logout in `clearHopDeny` (`bot_route.cpp:6222`). The closed-trip branch of `doFallback` calls it (`bot_route.cpp:3892`).

`bot_ai.cpp`

- `runSolo` (`bot_ai.cpp:7837`). A loaded destination zone whose walk failed stops as `route stuck` (`bot_ai.cpp:7846`). A destination zone that is not loaded stays `no starting area` (`bot_ai.cpp:7842`). Standing on the spot does not stop the activity.

No new setting. No new teleport path.

## What could not be verified

- This build was not started on the test server, and the client was not launched, so the new log lines were not seen in game.
- The characters' saved homepoint coordinates were not read. The database login was refused, and credential files were left alone.
- The navmesh result is an offline query of the shipped meshes, not a path the running map built for that bot. Why a complete path still produces under 5 yalms in 30 seconds (a deferred query, a speed of zero, collision at the crystal) was not separated further. `walkOn` was not changed, because these timers fail the plain 5-yalm test.
- `a home point` warp-walk stucks were not changed.

## Self-review

Reviewed the uncommitted diff in place with Bugbot, and with the bot-reviewer checklist. Both found no issues.

Checked here as well: `leaveAfterStuck` copies the goal, the stand, and the trip literal before it erases the walk, and every caller returns that result immediately. The first `stuck` in a city only stores a count of 1. `runSolo` says `route stuck` only when `goToSpot` failed and the bot is still in another zone. `gCrystalMiss` keeps index 0, which is a real home point. `std::optional` from `leaveAfterStuck` is tested in a boolean context. No local is named `stand`.

`bot_route.cpp` and `bot_ai.cpp` compiled and `xi_map` linked with no compiler errors. The worktree build then reported `BUILD OK` (33 bot objects).

## Log lines to watch

- `skips home point <N> in Southern San d'Oria` once per home-point index per process, on the first crystal give-up.
- `route failed (starter): stuck` on the first city failure. The following solo walk should log `leaves Southern San d'Oria for West Ronfaure (stuck)` or `East Ronfaure`, and should not log another `stops solo: no starting area` for that loop.
- `stops solo: route stuck` when a later solo walk fails and the field zone is loaded.
- The crystal-stuck plus gate-snap pair for the same bot should stop repeating every few minutes.
