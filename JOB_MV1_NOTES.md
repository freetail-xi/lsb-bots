# Job MV1 notes

Stage 1 only. With `MISSIONS` and `MOVE_MISSIONS` on, a mission trip walks to a zone line instead of calling `travel()`. The hourglass errand does the same when the step's zone is not the bot's zone. Warp, ship, chocobo, Home Point, and Survival Guide edges are not in this stage. Same-zone `walkZoneIn` and a same-zone hourglass unlock still call `travel()`, because that one move is what fires `onZoneIn`.

`MOVE_MISSIONS` defaults to false (`settings/bots.lua.example:144`, `bots.h:190-193`). It does nothing unless `MISSIONS` is also on. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## What changed

- `bots.h:190-214` reads the switch and the caps with `settingOr`. `MOVE_HOP_MINUTES` defaults to 30 (0 is treated as 1). `MOVE_PLANS_PER_TICK` defaults to 8 (0 is treated as 1). `MOVE_PLAN_MS` defaults to 2 (0 is treated as 1). Those three are not in `bots.lua.example`. A missing key keeps the default.
- `bots.h:1016` declares `moveToward`. It used to live in the anonymous namespace in `bot_ai.cpp`, so another file could not call it. The body is now `bot_ai.cpp:5149-5173`, after that namespace closes. It still calls `pathNear` and `stepSafely`, which stay in the anonymous namespace earlier in the same file. A null `PAI` or `PathFind` returns without moving.
- `bot_route.h` and `bot_route.cpp` are the planner and the walker.
- `bot_mission.cpp:15` includes the header. `dropTrip` (`bot_mission.cpp:217-221`) calls `dropRoute`, so a finished or stopped trip does not keep a search. `goTo` (`bot_mission.cpp:884-904`) calls `routeToZone` when the switch is on and the step's zone differs. `Failed` is `stopTrip(..., "no path")`. `Zoning` stamps `leftAt` if it is empty. Any other result clears `leftAt`, so the 30 second `kEventWait` (`bot_mission.cpp:873-880`) applies only while a zone change is in progress. The old `travel()` path (`bot_mission.cpp:906-924`) is unchanged when the switch is off.
- `walkZoneIn` (`bot_mission.cpp:1412-1424`): already in the destination, or the switch is off, still calls `travel()` once so `onZoneIn` runs. From another zone with the switch on it sets `looked` and does not travel, then falls through to `goTo`.
- `bot_hourglass.cpp:13` includes the header. `release` (`bot_hourglass.cpp:109-114`) calls `dropRoute`. The unlock (`bot_hourglass.cpp:527-541`) still calls `travel()` when the bot is already in Xarcabard, or when the switch is off. From another zone it sets `entered` and does not travel, so arrival does not `travel()` a second time. The cross-zone step (`bot_hourglass.cpp:545-573`) uses `routeToZone`. `Failed` is `fail(..., "no path")`, which still logs `bots: <name> hourglass errand stopped: no path`. The old `travel()` path (`bot_hourglass.cpp:575-588`) stays when the switch is off. Hourglass walking needs both switches, because `moveMissionsOn` checks both.

`travel()` in this tree (`bot_ai.cpp:6137`) is unchanged. It is still an instant move. It does not contain the zone-loop guard. That guard, in the sibling job, lives in `travel`. Here it runs only when a line cross is committed (`bot_route.cpp:506-552`), and the log line is the same: `bots: <name> zone loop (<zones>)` (`bot_route.cpp:547`).

## Zone lines

There is no SQL table. `CZone::LoadZoneLines` (`src/map/zone.cpp:351-372`) copies `settings->ZoneLines` into the private `m_zoneLineList` (`src/map/zone.h:330`). The public lookup is `GetZoneLine` (`src/map/zone.h:182`, `src/map/zone.cpp:325-328`). `zoneLine_t::nextSpawnPosition` (`src/map/zone.cpp:333-348`) cycles the line's 8 slots. The server tree is read only, so the graph is not built by walking that private list.

The graph reads the same file `LoadZoneLines` uses: `xi::data::loadZoneFile<xi::data::datasets::zones::settings::Dataset>` (`src/map/data/loader.h:51-78`). The records are `ZoneLineData` (`src/map/data/datasets/zones/settings/dataset.h:41-48`). The path is `data/zones/<zone>/zone.yaml` (`dataset.h:137-138`). The id is the little-endian fourcc from `packZoneLineId` (`src/map/data/datasets/zones/settings/dataset.cpp:47-59`). Tags whose first three characters are `zmr` or `zms` are mog-house lines and are not edges (`src/map/packets/c2s/0x05e_maprect.cpp:165-168`). Same-zone lines are omitted. A destination id at or above `MAX_ZONEID` (`src/map/zone.h:73`, 300) is omitted.

Each zone file is loaded once, on the first plan that needs it, and kept. Nothing is loaded while `moveMissionsOn` is false, because nothing calls the planner. A plan loads at most 2 new files and expands at most 48 zones, then pauses and resumes next think (`bot_route.cpp:52-53`, `bot_route.cpp:328-390`).

The cross does not send `0x05E`. A bot has no client. `tryCross` (`bot_route.cpp:554-605`) checks the same refusals as the packet, then writes the same fields: `ClearTrusts`, `status` `Disappear`, `loc.boundary` 0, `loc.destination`, `loc.p` from `nextSpawnPosition` on the live line, `charutils::SavePrevZoneLineID` of that line's id, `requestedZoneChange`, and pet persist (`src/map/packets/c2s/0x05e_maprect.cpp:365-366`, `:368`, `:396-401`). The live line is `GetZoneLine`, so the bot shares the zone's 8 spawn slots with players. A player must be within 40 yalms flat (`0x05e_maprect.cpp:318-327`). A rental chocobo (`0x05e_maprect.cpp:56-60`) cannot enter a zone whose misc lacks `Mount` (`0x05e_maprect.cpp:346-350`). Closed (`GetZoneIPP` 0), full (`IsZoneAtPlayerCap`), missing, and monstrosity are checked at the cross, not during the search. `GetZoneIPP` hits the database.

The zone tick sees `requestedZoneChange` and calls `SendToZone`. When `blowfish.status` is `BLOWFISH_PENDING_ZONE`, `bot_module.cpp:985-999` hands the bot off if this process is split and the destination is not local, otherwise `enterZone`. The walker does not call `queueHandoff`. If the destination is not local, the walk is dropped on this process (`bot_route.cpp:750-754`). The next map plans from the arrival.

## How a walk runs

`routeToZone` plans once per errand start and once per failure retry. A hop that is already chosen does not search again. The search is a zone-node Dijkstra, not one node per door. The cost to leave a zone is a straight line from the arrival of the cheapest way in (`bot_route.cpp:224-234`). Speed is `2 * GetSpeed() / 17`, matching `pathfind.cpp:52` and `BotPathOwner`'s `kPlayerSpeedScale` (`bot_move.cpp:33`, `:76`). A speed of 0 is treated as 80. Each line adds 10 seconds. A navmesh pair matrix does not fit the 2 ms budget. `guardWalk` queries the mesh for the hop that is actually walked.

The walker calls `guardWalk` and then `moveToward` (`bot_route.cpp:763-768`). It does not depend on `PATH_GUARD`. City courtesy stays inside `PATH_GUARD`. The walk aims at 4 yalms from the line and crosses as soon as the flat distance is 40 or less. One line is logged once per hop: `bots: <name> walks to zone line <tag> toward <zone>` (`bot_route.cpp:723`). `<zone>` is the line's destination (`prettyName` of the loaded zone, or `zone N`).

The hop cap is 30 minutes, both as the estimate (`bot_route.cpp:319`, `:358-360`) and as wall time from when the walk started (`bot_route.cpp:655-658`). A stuck replan does not reset that clock. A homepoint, or any arrival in a zone the current hop did not come from, clears the plan and the clock and searches again (`bot_route.cpp:706-717`).

Failure never calls `travel()`.

- `guardWalk` gives up (15 seconds under 2 yalms, one repath, then null): one replan from here (`bots: <name> route replanned`). If that plan's first line origin is within 2 yalms of the point that failed, the errand fails `same hop`. A second give-up also fails `same hop`.
- Estimate over 30 minutes: `over the hop cap`. No line path: `no zone line`.
- Those log `bots: <name> route failed: <reason>` (`bot_route.cpp:265`). The caller then logs the existing `no path` line.
- Engaged, a battle target, or dead: the walk pauses. It does not replan. Death still uses the existing homepoint menu. After the homepoint lands, the mission calls the planner again.
- A zone line that refuses (monstrosity, missing, closed, full, mounted) logs `bots: <name> zone line <tag> refused (<why>)`, steps 8 yalms back onto the mesh, and tries the cross once more next tick. The second refusal replans once.
- More than four destination changes in 30 seconds logs the zone-loop line once and the bot stands for 60 seconds. Same-zone is not counted. The count is taken when a cross is committed, not on every walk tick.

`goTo`'s 30 second wait is only the zone-change part of a hop. A walk may take the hop cap.

## Tick cost

One think passes one `now` into every bot (`bot_module.cpp:1084`), so the plan budget is shared. A think may start 8 searches or run for 2 ms, whichever comes first (`bot_route.cpp:246-260`). The design's 4 was sized for a much smaller pool. 8 is for about 550 bots online: a burst of 550 drains in about half a minute (`550 / 8` thinks at 400 ms), and a key-bot mission burst finishes in a tick or two. The time wall stays 2 ms because the 400 ms think already runs every bot. It is not raised toward one plan per bot. A search that is only walking does not take a slot. Real players are not bumped. The mission already yields the tick while the bot is fighting.

## Key off

`moveMissionsOn` is false when `MOVE_MISSIONS` is missing or false, or when `MISSIONS` is off. `goTo`, `walkZoneIn`, and the hourglass steps keep `travel()`. No zone file is loaded. No route log is written. `dropRoute` on a trip that never planned is a no-op.

## Not confirmed

- This tree was not compiled, and the client was not launched. `pathNear` and `stepSafely` are visible to the moved `moveToward` by the anonymous-namespace rule. That was not compiled.
- Whether one zone yaml fits inside the 2 ms slice was not measured. The cap pauses after two files. One file can still run past the slice.
- The estimate is a straight line, and the search is per zone rather than per door. A city with many doors can pick a longer walk than the best door. A Bastok 1-1 to Makarim is one line into Zeruhn Mines, zone 172 (`bot_mission_data.h:330`). A San d'Oria 1-1 farm walk leaves the city through Ronfaure. Neither was timed on a running server. The 30 minute cap is there so a nation crossing is not failed for being long. An optimistic straight line can also start a walk the mesh will later give up.
- A split-map cross is the existing `PENDING_ZONE` handoff. That path was read, not run.
- The era module is not loaded on Freetail. That is the owner's statement. Home Points are not implemented here.
- The second `server_log` step in `JOB_MV1_TEST.json` should time out. A match on `zone loop` is a failure. If the runner treats that timeout as a failure, read the server log from the start of the run through the walk line and the following minute. `zone loop` should not appear there either. The walk step only starts its window at the beginning of the run, and the loop step starts after the walk line has already matched.
