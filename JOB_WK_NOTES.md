# Job WK notes

The 540 `no path` stops are the mission log for every failed route. `goTo` maps `RouteMove::Failed` to that line (`bot_mission.cpp:1103-1107`). 409 `same hop` + 125 `no zone line` + 6 `over the hop cap` = 540. The 6 over-cap stops are the hop cap doing its job. There is no separate no-path bug. `travel()` is still not a fallback while `MOVE_MISSIONS` is on.

`settings/bots.lua` was not edited. This tree was not compiled. The client was not launched. Nothing was committed.

With `MOVE_MISSIONS` off, `routeToZone` is not called (`bot_mission.cpp:1100`, `bot_hourglass.cpp:545`) and a failed trip still waits `checkGap()` (`bot_mission.cpp:328-332`). The pool-loop change is the one behavior change with the switches off.

## same hop

South Gustaberg `z2z8` to Dangruf Wadi is `[-605.340, 33.826, -520.223]` (`data/zones/south_gustaberg/zone.yaml:37-39`). That origin is off the navmesh. `guardWalk` asks `snapPoint` for it (`bot_move.cpp:518-534`). `snapPoint` only accepts a mesh point within 5 yalms and 4 yalms of height (`bot_move.cpp:250-266`). The drop is the log line. `replan` clears the hops on that tick (`bot_route.cpp:737-747`). The next tick the search installed the same line, and `installHops` treated any hop whose origin was within 2 yalms of the failed point as the same hop, so the failure was immediate and the walk never moved.

`snapPoint` is unchanged. It is also the `PATH_GUARD` snap, and that path must stay as it is with the move switches off. The route walker snaps for itself.

- `lineMeshPoint` (`bot_route.cpp:2181-2201`) asks the zone mesh for the nearest valid point. No mesh, or an origin already on the mesh, keeps the origin. A point farther than 40 yalms flat (`kLineRange`) or 8 yalms of height is unreachable: the cross still uses the real origin and the 40-yalm check (`bot_route.cpp:2508`), so a stand farther than that can never cross. The walker aims at that mesh point (`bot_route.cpp:2539-2574`). `clearStuck` runs once when the line changes, not every tick, so `guardWalk`'s stuck timer still runs.
- An unreachable line is remembered by edge index (`bot_route.cpp:440-450`). The same destination's next-nearest unblocked line is tried in the same tick (`takeNextLine`, `bot_route.cpp:2250-2260`, used at `:2521`, `:2557`, `:2568`). A different line whose origin sits within 2 yalms is not the same hop. A warp still uses the 2-yalm check (`bot_route.cpp:457-465`).
- When no other line to that destination remains, `replan` runs once and the search skips blocked edges (`bot_route.cpp:674`, `:733-735`). A second replan fails `same hop` without another search (`bot_route.cpp:729-731`). That is the next route, then the failure. A failed trip does not replan on later ticks: `failRoute` drops the walk, and the mission wait below stops the trip being started again.

## no zone line

There is no SQL zone-line table. `CZone::LoadZoneLines` (`src/map/zone.cpp:351-372`) copies `data/zones/<zone>/zone.yaml` into the private `m_zoneLineList` (`src/map/zone.h:330`). The public lookup is `GetZoneLine` (`zone.h:182`). The planner reads the same files through `xi::data::loadZoneFile` (`src/map/data/loader.h:51-54`, path `data/zones/<zone>/zone.yaml` at `loader.h:40-47`). Mog tags and same-zone lines are not edges (`bot_route.cpp:311-320`). A destination id of 300 or above is omitted (`MAX_ZONEID`, `zone.h:73`).

Caedarva Mire, Aydeewa Subterrane, and Grand Palace of Hu'Xzoi do have lines:

- Caedarva (`data/zones/caedarva_mire/zone.yaml:12-107`) to Nashmau, Arrapago Reef, Talacca Cove, Alzadaal Undersea Ruins, and Hazhalm.
- Aydeewa (`data/zones/aydeewa_subterrane/zone.yaml:13-87`) to Wajaom Woodlands, Bhaflau Thickets, and Halvung.
- Hu'Xzoi (`data/zones/grand_palace_of_huxzoi/zone.yaml:13-31`) to Al'Taieu and The Garden of Ru'Hmet. The other two lines are same-zone and are not edges.

Those zones are not connected by a zone line to the three nations. Nashmau's lines only return to Caedarva (`data/zones/nashmau/zone.yaml:15-27`). Whitegate's zone line is Al Zahbi (`data/zones/aht_urhgan_whitegate/zone.yaml:15`); the mog line is same-zone and is skipped. Mhaura's zone line is Buburimu (`data/zones/mhaura/zone.yaml:15`). The ferry is a ship, not a zone line. The search explores that component (the 48-expand slice) and returns `PlanResult::None` in about a second, which is the `no zone line` with no `walks to zone line`.

A zone whose parsed edges are empty is logged once, when it is first loaded: `bots: <zone> has no zone lines` (`bot_route.cpp:337-341`).

`MOVE_WARPS` already adds a warp edge before this result. With that switch off, no warp is added. On `None`, if this walk has not already left the zone, one hop is installed to the nearest unblocked exit and the line is `bots: <name> walks out of <zone> toward <dest> (no line to the goal)` (`installEscape`, `bot_route.cpp:2263-2288`, called at `:2415`). Arrival clears that hop and searches again from the new zone (`bot_route.cpp:2578-2589`). A second `None` fails `no zone line`. A zone with no exit fails on the first `None`.

## backoff

`stopTrip` used to set `missionNext` to `checkGap()`, 30 seconds (`bot_mission.cpp:81-83`). That is why the same bots started the same step dozens of times.

With `MOVE_MISSIONS` on, a failed Walk, Farm, or Bcnm step waits 5, then 10, then 20, then 40 minutes (`bot_mission.cpp:326-351`). The step is nation, mission, and fact (`bots.h:799-802`). A different step starts again at 5. Follow and a rank trip keep the 30 second gap. The line `bots: <name> waits N minutes before this mission step` is printed once, in `stopTrip` (`bot_mission.cpp:354-357`), not every tick. `missionNext` is what stops the retry. Completing the mission clears the counter (`bot_mission.cpp:860-864`). Yielding to a player still uses `backoff` and the 30 second gap.

## pool zone loop

The 95 lines are one party. Rorotori 19, Celette 19, Amaine 19, Loreline 16, Heleline 12, and Ferris 10 add up to 95. Seeking does not run for them: `freeBot` is false while they are in a party or own a recruit row (`bot_ai.cpp:2765-2775`).

`startHeadOut` writes the camp onto the recruit row while the leader is still in town (`bot_ai.cpp:2101-2113`). A member whose `nextHeadOut` is still set does not copy that outing (`joinOuting`, `bot_ai.cpp:1434`), so `returnUntil` stays empty. The yank then sends them to `rec->zone` (`bot_ai.cpp:8366-8382`). The next tick `follow` sends them back to the leader (`bot_ai.cpp:804-823`). Five of those instant `travel()` calls in 30 seconds log `zone loop` (`bot_ai.cpp:764`) and hold for 60 seconds (`bot_ai.cpp:767`). The hold then clears the hops, and the same two targets fire again. That is the ~63 second repeat. San d'Oria against Ronfaure is that city's neighbor camp. San d'Oria against Sarutabaruta is the same pair when the camp row is a Windurst field.

- `follow` does not cross zones while the leader is a pool bot, a camp has been picked (`campAvg > 0`), and the leader is not in that camp zone (`bot_ai.cpp:806-814`). Once the leader is in the camp, follow is allowed.
- A member is not yanked to that camp unless the leader is already there or is walking out (`returnUntil` set) (`yankHeld`, `bot_ai.cpp:7168-7190`, used at `:8379`). The leader's own head-out still zones them.
- The travel() guard is unchanged for the 60 second hold. On the tick it first logs, a pool bot (`key_bot` 0, and not a JP bot) is marked (`noteZoneLoop`, `bot_ai.cpp:6396-6416`, called at `:6474` and `:6487`). The next `think` drops the target (`bot_ai.cpp:8339`): leave or disband by the existing party packet (`dropZoneLoop`, `bot_ai.cpp:7193-7247`), `endRecruit` when this bot is the leader, and the return camp is cleared. The line is `bots: <name> drops the zone loop for 30 minutes`. For 30 minutes that bot will not take that leader's invite (`bot_ai.cpp:7979`, `bot_module.cpp:1748`) and will not head to that camp (`bot_ai.cpp:2095`, `:7170`). A Keystone or JP bot is not dropped, so a mission `travel()` chain with the move switch off does not break up those parties.
