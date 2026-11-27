# Job WK2 notes

Worktree only. Not compiled. The game client was not launched. `settings/bots.lua` was not edited. Nothing was committed.

Fixes 2 through 6 run only while a move switch is on (`MOVE_MISSIONS`, `MOVE_TOUCH`, or `MOVE_WARPS`). With those switches off, follow, combat, and `moveToward` are unchanged. Fixes 1 and 7 are bug fixes and apply either way.

## 1. Pool-bot zone loops

Mirissa (Windurst Waters ↔ East Sarutabaruta) and Heleline (Southern San d'Oria ↔ East Ronfaure) are the same pair of callers. Both bots are `key_bot` 0, so they are not the follow/yank loop from WK.

**Cause.** `vendorScore` (`bot_shop.cpp:145`) scores every home-nation vendor the same (`-20000` at `bot_shop.cpp:167`) and keeps the first one on a tie (`bot_shop.cpp:1028`). The first San d'Oria vendor is Ashene in Southern San d'Oria (`bot_shops_data.h:2631`). The first Windurst vendor is Chomo Jinjahl in Windurst Waters (`bot_shops_data.h:2663`). `neighborZones` (`bot_ai.cpp:1542`) puts East Ronfaure (101) next to Southern San d'Oria (230) and East Sarutabaruta (116) next to Windurst Waters (238).

`shopSellIfNeeded` runs during a Solo, Seeking, Farm, or Gather activity (`bot_ai.cpp:8981`). `onShopTrip` then `travel()`s to that city (`bot_shop.cpp:887`). The activity spot is kept, so `goToSpot` (`bot_ai.cpp:3643`) `travel()`s back to the field on the next think, including the same tick when the shop trip ends (`bot_ai.cpp:8983` falls through to `runActivity` at `bot_ai.cpp:8993`). Five hops inside 30 seconds is the zone-loop line. The drop then set `zoneAvoidUntil` for one leader id and one camp (`bot_ai.cpp:7328`). A bot in no party, with no recruit and no return camp, stores 0 and 0, so `zoneLoopAvoids` never matches. `travel()` itself did not look at the 30 minute mark. After the 60 second hold the same two callers ran again, about 63 seconds apart.

A shop that arrived and found no vendor (`bot_shop.cpp:914`) or a null bag (`bot_shop.cpp:505`) cleared the trip without `shopNoSell`, so the next field tick started it again.

**Fix.**

- The zone-loop line names the callers, in the order they fired (`bot_ai.cpp:815`). Each `travel()` passes its own name: `shop`, `bazaar`, `fish`, `craft`, `auction`, `prey`, `roam`, `recruit`, `dynamis`, `starter`, `balance`, `follow`, `camp`, or the activity name from `goToSpot` (`solo`, `seeking`, `farm`, `gather`). The next run should show `shop` and one of those field names.
- `dropZoneLoop` records a 30 minute deadline on the character id (`bot_ai.cpp:7328`, `holdZoneTravel` at `bot_ai.cpp:707`). `travel()` returns before it moves when that deadline is still ahead (`bot_ai.cpp:6509`, `zoneTravelHeld` at `bot_ai.cpp:712`). That check is the first gate after the origin refusal, so it covers every caller, including `balance` and `starter`, which run before the bot is in `gOnline`. Keystone and JP bots return before the deadline is set (`bot_ai.cpp:7294`).
- A Solo, Seeking, Farm, or Gather bot does not start a sell trip in another zone (`bot_shop.cpp:1050`). A vendor in the current zone still can. `goToSpot` does not zone away while a shop, fish, craft, or auction trip is set (`bot_ai.cpp:3658`).
- A missing vendor and a null bag set `shopNoSell` (`bot_shop.cpp:915`, `bot_shop.cpp:505`) so the trip is not rebuilt every tick.

## 2. `mission stopped: event not started`

**Cause.** `talkAt` (`bot_mission.cpp:2146` before this change) sent the talk once, from wherever the bot was standing, then stopped after 30 seconds. The server accepts a talk inside 6 yalms and only from a character that has finished zoning (`0x01a_action.cpp`). A bot that had just zoned, or that was still walking up, sent a talk the server dropped. The same one-shot wait was on the area trigger, both zone-in waits, and the rank-crystal talk.

**Fix.** Only while `MOVE_MISSIONS` is on. The bot waits until it is fully in the zone (`usable`: zone loaded, status Normal, not zoning) and, for an NPC, inside 6 yalms (`talkTarget`, `bot_mission.cpp:2175`). Out of range, it walks the rest of the way. If the event still does not open, the talk is sent twice more (`eventMissed`, `bot_mission.cpp:2160`, `talkTries` on `MissionTrip` in `bots.h`) and the NPC is resolved again in case the id was stale. The third miss stops the trip with the same line. Quiet steps, crystals, and rocks still retry without counting. With the switch off, the first miss still stops immediately.

## 3. Stuck walking to a Survival Guide

**Cause.** The touch detour and the warp walk used the NPC's exact position (`bot_route.cpp` `guardWalk` of `PNpc->loc.p`). Mamook `219.4,-24.0,-102.6` and Oldton Movalpolos `-260.6,8.0,-55.4` are off the navmesh, so `guardWalk` gave up and the detour returned true the whole time. That held the mission hop (`bot_route.cpp` returns `Moving` while `detour` is true).

**Fix.** Only the guide, and only while touch or warps are on. The walk target is the nearest navmesh point that is still inside talk range (`guideStand`, `bot_route.cpp:1839`), computed once per try. If there is no such point, or `guardWalk` gives up, or the bot reaches that point and is still out of talk range, the zone is remembered (`gGuideMiss`, `missGuide` at `bot_route.cpp:1833`). `chooseTouch` and `considerWarps` skip that zone's guide after that. The detour returns false and the warp hop replans, so the mission line is not held. Home Points still walk to the crystal.

## 4. Home Point warps cost 0 gil

The bot paid. 0 gil is the price.

`scripts/globals/homepoint.lua` `getCost` (`homepoint.lua:145`) returns 0 when both crystals share a non-zero group. Otherwise it is `500 * dest.fee`, divided by 5 with Rhapsody in White. `goToHP` calls `delGil` on the teleport branch (`homepoint.lua:180`) and then `setPos`. The bot's option is teleport (`kHomeTeleport = 2` at `bot_route.cpp:80`, stored in the warp option). `homeCost` (`bot_route.cpp:1441`) matches `getCost`. The route search prefers the cheaper warp, so a free same-group crystal is chosen whenever it is legal.

`noteWarp` logs the gil actually removed (`bot_route.cpp:2065`), measured before the menu and after the script. The warps changed zone, so `setPos` ran and `delGil` ran with a cost of 0. The Survival Guide on the same run cost 1000 (`guideCost`, `bot_route.cpp:1452`), which is the price without Rhapsody in White. The era Home Point menu is not the one in use: `RESTRICT_CONTENT` is 0 and `ENABLE_SOA` is 1 (`settings/default/main.lua:25` and `:36`), and `HOMEPOINT_TELEPORT` is 1 (`main.lua:320`), so `homeWarpOpen` (`bot_route.cpp:1436`) uses the stock menu.

No code change.

## 5. Missing snap, next-best, and route-out lines

**Cause.** The three paths already ran. `lineMeshPoint` did not log. `adoptLine` logged `tries zone line`. `installEscape` logged `walks out of`. The backoff line was already there (`bot_mission.cpp:352`, `waits N minutes before this mission step`) and is why trips per bot fell. It only prints for a failed Walk, Farm, or Bcnm while `MOVE_MISSIONS` is on.

**Fix.** Each path logs once per bot per line or zone (`routeNoted`, `bot_route.cpp:2334`):

- `snap zone line` when the mesh point is not the origin (`bot_route.cpp:2667`)
- `next-best zone line` when another exit is taken (`bot_route.cpp:2355`)
- `route out of` when the bot leaves a zone that has no line to the goal (`bot_route.cpp:2399`)

These run only inside the zone-line walker.

## 6. Tick cost

**Cause.** A finished route is already cached on the walk (`Walk::hops`). Planning stays inside the existing budget (8 searches or 2 ms per think). The per-tick cost with walking on is `moveToward`: every routing bot called `pathNear` (`PathTo`, and `findClosestValidPoint` when that fails) and then `stepSafely` (`moveAlongSurface`) on the ticks the path was not already being followed. A guide or line that failed the mesh did that every tick, for every bot on a route.

**Fix.** A bot with a route in progress gets one navmesh path query per second (`meshDue`, `bot_ai.cpp:5419`, used at `bot_ai.cpp:5442`). Between queries it keeps following the path it already has. `routeActive` (`bot_route.cpp:2411`) is false when the move switches are off, and then `moveToward` is the old code. `guardWalk`'s own mesh snap still runs only when the destination changes. `chooseTouch` still scans NPCs once per hop.

## 7. `delItem: Shipegishepige kept item in slot N`

**Cause.** `CLuaBaseEntity::delItem` (`lua_base_entity.cpp:4699`) finds the first slot of that item id, then `Transaction::take` (`transaction.cpp:505`) fails when that slot holds less than the requested quantity, or when the item is still worn or busy. The error text is `lua_base_entity.cpp:4706`. The bag purge and the linkpearl room-maker passed a specific stack's quantity to `delItem(id, qty)`. An earlier, shorter stack of the same id was the slot `take` refused. The gear swap under `PLAYER_ITEMS` deleted the old piece even when the new one was not actually equipped (`bot_gear.cpp:1234`).

**Fix.**

- The purge deletes that slot with `delItemAt`, and skips a busy, priced, or worn stack (`bot_gear.cpp:1353`, the call at `bot_gear.cpp:1369`).
- Linkpearl room uses the same slot delete (`bot_linkshell.cpp:142`).
- The `PLAYER_ITEMS` swap deletes the old piece only after `getEquipID` shows the new one is on (`bot_gear.cpp:1234`), matching the other gear path.
- A shop sell skips a busy stack (`bot_shop.cpp:514`). A mission trade skips a busy or worn stack (`bot_mission.cpp` in `sendTrade`).

This is the one-off. The bot did hold the item. `delItem` was aimed at a different slot than the one the quantity was counted from.

Build fixes. The worn check in `sendTrade` had one extra brace (`bot_mission.cpp`, the line after the `worn` continue), which closed the function and then `namespace bots`, so `missionFinish` was parsed at global scope (`Bot` not in scope). That brace is gone. `getEquip` is `CItemEquipment*` and the bag item is `const CItem*`; both worn checks cast the equip pointer (`bot_linkshell.cpp` `ensureRoom`, `bot_mission.cpp` `sendTrade`). `approachCircle` and `approachMap` stay: `walkCircle` and `shadowCircle` call the first, `walkNpc` and `walkZoneIn` call the second.
