# Job MV3 notes

Stage 3 only. With `MISSIONS`, `MOVE_MISSIONS`, and `MOVE_WARPS` on, a mission walk or an hourglass crossing may take one Home Point teleport, one Survival Guide teleport, or one Warp / Warp II. The bot talks or casts. The stock script deletes the gil and moves the character. This code sends the client packet and reads the gil and the death homepoint afterwards.

`MOVE_WARPS` defaults to false (`settings/bots.lua.example:150`, `bots.h:202-205`). It does nothing unless `MOVE_MISSIONS` is also on, and that still needs `MISSIONS`. `MOVE_TIE_SECONDS` defaults to 60 (`bots.h:208-211`) and is not in `bots.lua.example`. A missing key keeps 60. The hop cap stays `MOVE_HOP_MINUTES`, default 30 (`bots.h:220-223`). `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

Airships, ferries, chocobo rental, and outposts are later stages. This search has no edges for them. `travel()` is still not a fallback.

## What changed

- `bots.h:202-211` reads `MOVE_WARPS` and `MOVE_TIE_SECONDS` with `settingOr`.
- `bot_route.h:41-44` `routeWarpOption` is the teleport option for an open Home Point or Survival Guide menu. `routeWarpNote` logs the gil the script took.
- `bot_mission.cpp:1977-1981` and `bot_hourglass.cpp:704-707` send that option before the stage 2 option 0. A paid menu is not closed with 0.
- `bot_route.cpp:2143-2153` `routeTouchMenu` is false while the paid menu is open, so the stage 2 hook does not answer it.
- The search is two layers when the switch is on (`bot_route.cpp:390-391`). Layer 0 is zone lines. A warp leaves layer 0 and lands on layer 1 (`bot_route.cpp:631`, `:1430`). Lines stay in the layer they started in. A route therefore holds one warp. `chainOf` (`bot_route.cpp:494`) turns a line index into a line hop and a link index into the warp.
- `relaxNode` (`bot_route.cpp:456`) keeps the faster label when it beats the other by more than the tie band. Inside the band it keeps the one that spends less gil. An over-cap label does not replace a legal one. A settled node is left alone. The goal uses the same comparison (`bot_route.cpp:600-608`) and is remembered on the search, so a slice that returns pending still has it. The route is installed when the open set is empty or the tie window has closed (`bot_route.cpp:584-588`, `:669`). With the switch off, the first goal ends the search, which is the stage 1 rule.
- Time is a straight line at the same speed as the line hops, plus 10 seconds for the zone change. A Home Point or Survival Guide adds the walk to that NPC. Warp adds the cast time and 3 seconds (`bot_route.cpp:74`, `scripts/globals/spells/enhancing_teleport.lua:33-34`).
- Gil the bot does not have is not an edge. The same check runs again at the NPC (`bot_route.cpp:2097`). A rental chocobo skips a destination that does not allow a mount, the same rule as a line.
- A real player within 6 yalms of the NPC is a crowd (`bot_route.cpp:70`, `src/map/packets/c2s/0x01a_action.cpp:264`). The bot stands and does not talk. That wait does not spend the stuck replan. The hop cap is the backstop. Other bots are not a crowd.
- `zoneLoopBlocked` runs once, on the tick the warp is committed, not on every walk tick.
- A failed warp replans once, and the failure remembers the kind and the spot. A line failure can replan into a warp at the same place. A second plan that starts with the same warp fails `same hop`. A zone the plan did not enter drops the plan and searches again (`dropPaidPlan`). That path does not call `travel()`.

## Home Point

Stock `xi.homepoint.onTrigger` (`scripts/globals/homepoint.lua:186-214`) runs when `HOMEPOINT_TELEPORT` is 1. The default is 1 (`settings/default/main.lua:320`). The choices are `SET_HOMEPOINT = 1`, `TELEPORT = 2`, `SAME_ZONE = 3` (`homepoint.lua:135-137`). `onEventFinish` (`homepoint.lua:282-299`) calls `setHomePoint` for choice 1 (`:286-287`) and `goToHP` for choice 2 or 3 (`:293-297`). The option this stage sends is `2` with the destination index in the high 16 bits (`bot_route.cpp:76`, `:1507`). Choice 1 is not sent. Same-zone teleport is not offered: `SAME_ZONE` deletes gil and does not `setPos` (`homepoint.lua:164-167`).

`goToHP` (`homepoint.lua:156-183`) reads `originIndex`, which `onTrigger` stored from the crystal that was talked to (`:210`). The cost (`getCost`, `:145-154`) is 0 when both crystals share a non-zero group. Otherwise it is `(500 * dest.fee) / (5 if the bot has Rhapsody in White, else 1)`. Lua division of these integers matches that. `goToHP` then `delGil` and `setPos` (`:180-181`). `delGil` (`src/map/lua/lua_base_entity.cpp:9966-9996`) returns false when the gil is short and still lets `setPos` run, so the gil is checked before the packet is sent. The logged gil is the drop in inventory slot 0, the stack `getGil` reads (`lua_base_entity.cpp:9848-9864`), not the estimate.

The destination bit must already be set (`homepoint.lua:176-178`). The crystal talked to is the closest one in the current zone that the bot can pay from. Talking runs `onTrigger`, which calls `addTeleport` for an unregistered origin (`homepoint.lua:200-201`) before the menu. That write is the script. The death homepoint is the option 1 path, which is not sent.

The table is `kHome` (`bot_route.cpp:897`), index 0-121, from `homepoint.lua`. Index 9 is Bastok Mines, group 2, fee 1, zone 234 (`:907`). Index 54 is Giddeus, group 0, fee 2, zone 145 (`:952`). Bastok to Giddeus is `500 * 2` = 1000 gil, or 200 with Rhapsody in White. Index 67 is Al Zahbi at 0, 0 and is marked dead (`:965`), so it is neither an origin nor a destination. The NPC name and local number still come from `kCrystals` (`:1023`). Bastok Mines `HomePoint#1` is index 9 (`:1089`, `scripts/zones/Bastok_Mines/npcs/HomePoint#1.lua:9-13`).

A walk logs `bots: <name> walks to a home point toward <zone>` once (`bot_route.cpp:2297`). After the script takes the gil and requests the zone change, the line is `bots: <name> warps by home point <index> to <zone> for <gil> gil` (`:1958`). If `profile.home_point` differs from the copy taken before the talk, the next line is `bots: <name> home point changed` (`:1972`), the same failure line as stage 2.

The era menu is `modules/custom/lua/homepoint.lua`. It is enabled with `Module:new(..., xi.pre(xi.expansion.SOA))` (`:9`). `xi.pre` is true only when `RESTRICT_CONTENT` is on and `ENABLE_SOA` is off (`modules/module_utils.lua:79-95`). The file loads when `modules/init.txt` names it or a directory that contains it (`src/map/utils/moduleutils.cpp:317-326`). This tree's `init.txt` does not name it. `RESTRICT_CONTENT` is 0 and `ENABLE_SOA` is 1 (`settings/default/main.lua:25`, `:36`). Home Point edges exist when `HOMEPOINT_TELEPORT` is 1 and that era menu is not both listed and enabled (`bot_route.cpp:1355`, `:1389`). The file list is read once. `HOMEPOINT_TELEPORT` is read on every plan. If `init.txt` cannot be opened, the stock menu is used.

## Survival Guide

`xi.survivalGuide.onTrigger` (`scripts/globals/teleports/survival_guide.lua:42-55`) registers on the first click and returns without a menu (`:26-37`, `:51-54`). The next click starts event 8500 (`:100`). `onEventFinish` (`:151-236`) teleports when the low byte is `TELEPORT` = 1 (`:14`, `:156`), the menu id (`option >> 16`) is 97 or less (`:160-162`), the zone differs, the bot is within 6 yalms (`:177`), the destination bit is set, and the gil is paid. The gil is 1000, or `floor(1000 / 5)` = 200 with Rhapsody in White (`:187`, `:201`). Valor is bit 8 of the option (`:206`) and the tutorial bypass is bit 9 (`:207`). Both stay 0, so the bot pays gil. `allMogTabletsFound` is hardcoded false (`:193`). There is no era override. The option is `1` with the menu id in the high 16 bits (`bot_route.cpp:1543`).

`kGuides` (`bot_route.cpp:1148`) is the stage 2 bit and set, plus the menu id and the stand. All 98 menu ids are 97 or less. Bastok Mines is bit 25, set 0, menu 1 (`:1240`). A first click that only registers is talked again on the next tick. The walk line is `bots: <name> walks to a survival guide toward <zone>` (`bot_route.cpp:2301`). The payment line is `bots: <name> warps by survival guide to <zone> for <gil> gil` (`:1964`).

## Warp and Warp II

The spell is offered from a layer-0 zone when the bot is not mounted, the death homepoint is another zone with a real position, and either the main job or the sub job passes `spell::CanUseSpellWith` (`src/map/spell.cpp:886-892`) and `CCharEntity::CanUseSpell`, with MP at least `getMPCost` (`bot_route.cpp:1553-1570`). `CanUseSpellWith` requires the level to be greater than the job requirement (`spell.cpp:892`). The cast packet is `0x01A` `CastMagic`. While Healing, the bot sends `0x0E8` camp off and waits. The cast line is `bots: <name> casts warp` or `casts warp II` (`bot_route.cpp:1968`), written when `requestedWarp` becomes `WarpRequest::Warp` (`src/map/lua/lua_base_entity.cpp:3705`) or the zone change is visible. The shorter cast is kept, so Warp wins when both are usable. The landing is `profile.home_point`. Gil is 0. It counts as the one warp.

## Key off

`moveWarpsOn` is false when `MOVE_WARPS` is missing or false, or when `MOVE_MISSIONS` or `MISSIONS` is off. The search is one layer, the tie band is 0, and `considerWarps` is not called. The first goal ends the search. `routeWarpOption` is empty, so a mission cutscene is finished the way it was before this stage. A paid menu that is already open is ended with option 0 (`declineTouchMenu`) and the plan is dropped. The next search is zone lines. No warp line is written.

## Not confirmed

- This tree was not compiled, and the client was not launched.
- The walk time is a straight line. A crystal the mesh cannot reach ends that hop in a replan, then `same hop` if the next plan starts there again.
- Two warps that would land on a node already settled keep the label from the expansion that settled it. Warps out of the same zone are compared before that destination is settled.
- Home point index 82 is zone 10 in `kCrystals` (`bot_route.cpp:1030`) and zone 9 in `kHome` (`:980`), which is `homepoint.lua`'s Pso'Xja destination. The NPC script lives under `scripts/zones/PsoXja/` and its `!pos` comment says zone 10. Departure looks up the NPC with `kCrystals`. Landing uses `kHome`. The stage 2 table was left as it was.
- A bot whose level equals the Warp requirement fails `CanUseSpellWith` and walks. One level over, with the spell, the recast ready, and the MP, can cast.
- `HOMEPOINT_TELEPORT` other than 1, or the era menu both listed and enabled, leaves Home Point out of the search. Survival Guide and Warp stay. A bot with the Giddeus bit and no gil walks. A bot with less than 1000 gil and no Rhapsody in White does not take the Bastok-to-Giddeus crystal.
