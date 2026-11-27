# Job MV2 notes

Stage 2 only. With `MISSIONS`, `MOVE_MISSIONS`, and `MOVE_TOUCH` on, a mission walk or an hourglass crossing that is already using zone lines may step off the hop once to register one Home Point or one Survival Guide. The bot talks. The stock script writes the teleport bit. This code only reads `teleport.homepoint` and `teleport.survival`. The Home Point menu is ended with option 0, so the death homepoint stays where character creation put it, and the bot does not take a teleport.

`MOVE_TOUCH` defaults to false (`settings/bots.lua.example:149`, `bots.h:196-199`). It does nothing unless `MOVE_MISSIONS` is also on, and that still needs `MISSIONS`. `MOVE_DETOUR_MINUTES` defaults to 2 (`bots.h:202-205`) and is not in `bots.lua.example`. A missing key keeps 2. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

The era module is not loaded, so `modules/custom/lua/homepoint.lua` (the pre-SoA menu that only sets the death homepoint) does not run. The stock scripts do.

## What changed

- `bots.h:196-205` reads the switch and the detour cap with `settingOr`.
- `bot_route.h:30` passes the bot and the packet system into `routeToZone`. Null skips the detour, so a caller that only wants the line walk is unchanged. `bot_route.h:36` `routeTouchMenu` is the name check the event hooks use.
- `bot_mission.cpp:1069` and `bot_hourglass.cpp:556` pass the bot and the packets.
- The detour lives in the walker. After the hop is announced (`bot_route.cpp:1388`), `detour` runs (`bot_route.cpp:1395`). While it returns true the bot is walking to the crystal or standing on the menu, and it does not cross the line. When the detour is finished or skipped, the same hop continues.
- The scan is `chooseTouch` (`bot_route.cpp:1057`). It runs when that hop's phase is still `None` (`bot_route.cpp:1167`), then the phase is `Going`, `Waiting`, or `Done`. A later tick of the same hop does not scan again. A new hop clears it (`bot_route.cpp:1161-1166`). So does a replan (`bot_route.cpp:511`), a fresh plan (`bot_route.cpp:351`), and an arrival in a zone the plan did not enter (`bot_route.cpp:1382`).
- One registration per hop. A Home Point whose extra walk is inside the cap is taken before a Survival Guide (`bot_route.cpp:1055-1056`). The guide is the detour when no unregistered crystal fits. In a starter city the crystals fit, so a 1-1 that leaves the city registers a crystal. A later hop through that city, once those crystals are registered, can take the guide. Zeruhn Mines has a guide and no crystal (`bot_route.cpp:878`).
- The extra time is a straight line at the same speed as the hop estimate (`walkSeconds`). It is the walk to the NPC plus the walk from the NPC to the line, minus the walk straight to the line. Anything over `MOVE_DETOUR_MINUTES` (default 2) is skipped.
- A real player within 6 yalms of the NPC is a crowd (`bot_route.cpp:61`, `:984`). Other bots are not. The 6 yalms is the talk range in `src/map/packets/c2s/0x01a_action.cpp:264`. The walk stops inside 4 yalms (`kLineStand`, `bot_route.cpp:52`), which is inside that range.
- The talk is `0x01A` `Talk` (`bot_route.cpp:992-999`). The menu answer is `0x05B` `EVENTEND` with `EndPara` 0 (`bot_route.cpp:1002-1019`). Mode `End` (`src/map/packets/c2s/0x05b_eventend.cpp:61`) calls `OnEventFinish` with that option (`:63`).

## Home Point

Stock `xi.homepoint.onTrigger` (`scripts/globals/homepoint.lua:186-214`) registers on the first talk and then opens the menu. With `HOMEPOINT_TELEPORT == 1` (the default in `settings/default/main.lua:320`), an unset bit calls `addTeleport` (`homepoint.lua:201`) before `startEvent` (`:213`). That write is the script, reached by the talk packet. This code does not call `addTeleport`.

The menu choices are `SET_HOMEPOINT = 1`, `TELEPORT = 2`, and `SAME_ZONE = 3` (`homepoint.lua:135-137`). `onEventFinish` (`homepoint.lua:282-299`) calls `setHomePoint` only for choice 1 (`:286-287`) and `goToHP` only for choice 2 or 3 (`:293-297`). Option 0 is neither, so the death homepoint is left alone and `setPos` does not run.

The crystal's global index is the `hpIndex` in that zone's `HomePoint#N.lua`. Bastok Mines `HomePoint#1` is event 8700 and index 9 (`scripts/zones/Bastok_Mines/npcs/HomePoint#1.lua:9-13`, `bot_route.cpp:746`). Southern San d'Oria `#1` is index 0 (`scripts/zones/Southern_San_dOria/npcs/HomePoint#1.lua:9-10`, `bot_route.cpp:735`). The NPC's internal name is the script name `HomePoint#N` (`src/map/utils/zoneutils.cpp:179`). The bit is `index % 32` in set `index / 32` (`homepoint.lua:195-196`), the same split `hasTeleport` reads (`src/map/lua/lua_base_entity.cpp:3958`). Index 67 is Al Zahbi and is not in the table. The read is `teleport.homepoint.access` (`bot_route.cpp:1050-1052`).

A registered crystal logs `bots: <name> registers home point <index> in <zone>` (`bot_route.cpp:1037`). If `profile.home_point` differs from the copy taken before the talk, the next line is `bots: <name> home point changed` (`bot_route.cpp:1042`). If the talk's menu sets `requestedZoneChange`, the next line is `bots: <name> warped from the home point` (`bot_route.cpp:1046`). Those two are the failure lines. A correct registration logs only the first.

Events are 8700 through 8704, one per crystal in the zone. The walker does not branch on the id. It ends whatever event the talk opened, with option 0.

If the end packet does not close the menu on the talk tick, the walker stands. The next think is already inside `isInEvent`, which returns before `routeToZone`. `missionFinish` (`bot_mission.cpp:1977-1980`) and `hourglassFinish` (`bot_hourglass.cpp:704-707`) see `routeTouchMenu` and send the same option 0, and they do not stop the trip or fail the errand. The hop then notices the bit.

A talk that neither sets the bit nor opens a menu stands for 30 seconds (`kTouchWait`, `bot_route.cpp:63`, the mission `kEventWait`) and then the hop continues. A `guardWalk` give-up on the way to the NPC skips the detour and continues the hop. It does not fail the errand and it does not call `travel()`.

## Survival Guide

`xi.survivalGuide.onTrigger` (`scripts/globals/teleports/survival_guide.lua:42-55`) looks the zone up in `survival_guide_map.lua` and calls `checkForRegisteredSurvivalGuide` (`survival_guide.lua:26-37`). An unset bit gets `messageSpecial` and `addTeleport` (`:30-31`), and the function returns without `startEvent` (`:33`, `:53-54`). Event 8500 (`survival_guide.lua:100`) runs only when the guide is already registered. The first click is only the talk packet.

The bit is `groupIndex - 1` in set `group - 1`, the pair `hasTeleport` is given (`survival_guide.lua:27`, `:31`). Bastok Mines is group 1, groupIndex 26, so bit 25 set 0 (`scripts/globals/teleports/survival_guide_map.lua:281-286`, `bot_route.cpp:897`). Zeruhn Mines is group 4, groupIndex 1, so bit 0 set 3 (`survival_guide_map.lua:1062-1067`, `bot_route.cpp:878`). The NPC script name is `Survival_Guide`.

A registered guide logs `bots: <name> registers survival guide in <zone>` (`bot_route.cpp:1033`). There is no menu to decline on that first click. `onEventFinish` teleports only for option 1 of event 8500 (`survival_guide.lua:151-157`, `:236`), which this stage does not send.

## Key off

`moveTouchOn` is false when `MOVE_TOUCH` is missing or false, or when `MOVE_MISSIONS` or `MISSIONS` is off. The hop is not scanned. No talk is sent. No registration line is written. `routeTouchMenu` is not consulted, so a mission cutscene is finished the way stage 1 finished it. The zone-line walk is unchanged.

## Not confirmed

- This tree was not compiled, and the client was not launched.
- `HOMEPOINT_TELEPORT` is 1 in `settings/default/main.lua:320`. If a server sets it to anything else, `onTrigger` returns at `homepoint.lua:190-192` without `addTeleport`. The walker still answers option 0, so the death homepoint stays, and the registration line does not appear because the bit was not set.
- The extra time is a straight line. A crystal the mesh cannot reach is skipped when `guardWalk` gives up, and the hop continues.
- A real player within 6 yalms of every crystal and guide that would have fit skips the hop's detour. The test needs Ddd off those NPCs.
- The same-tick `0x05B` after `0x01A` matches the mission runner, which talks and then ends an event in one think when the event is already open. A rate limit that drops the end packet is the path the mission and hourglass hooks close on the next think.

## Build fixes

`packets` was not in scope at `routeToZone` (`bot_mission.cpp:1069`). `goTo` (`bot_mission.cpp:1046`) takes `PacketSystem&` and passes that pointer through, and `walkArea`, `walkFarm`, `walkNm`, and `walkSlay` take it from `runFact`, as the other step functions do. The hop is unchanged. The game was not launched.
