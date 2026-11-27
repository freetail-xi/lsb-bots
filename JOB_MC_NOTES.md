# Job MC notes

Stage (c): with `MISSIONS`, `MISSION_RANK`, and `MISSION_ABROAD` on, a key bot finishes nation mission 2-1 and walks Journey Abroad (2-3) through both foreign nations' talks and trades. It stops when the next step is a BCNM. The fight is stage (d). 2-1 is finished in this stage, including the certificate turn-in, Ayame, and Tosuka-Porika.

`MISSION_ABROAD` defaults to false (`settings/bots.lua.example:146`, `bots.h:201-205`). It is on only when `MISSIONS` and `MISSION_RANK` are also on. `settings/bots.lua` was not edited.

The facts are generated. `python -I tools/build_missions.py /home/cocien/src/server-ref` wrote `bot_mission_data.h` (138 facts). That header is not edited by hand.

This tree was not compiled. The game client was not launched.

## What changed

- `bots.h:201-205` is `missionAbroadOn()`. `settings/bots.lua.example:146` is the switch.
- `tools/build_missions.py` emits the 2-1 and 2-3 facts, the fossil-rock list, and the three NM ids. New fact fields are `quiet`, `gate`, `fork`, and `hintZone`. Guard rows gained `turnin` (Ambrotien 2005, Endracion and Grilau 1005).
- `bot_mission.cpp:90-132` is the long chain, used only while `missionAbroadOn()` is true (`bot_mission.cpp:441-460`). The 1-1 through 1-3 chains are unchanged when the switch is off.
- `ready()` (`bot_mission.cpp:340`) skips completed-mission ids 4 and 11, so optional 2-2 does not block 2-3 (`bot_mission.cpp:353-362`). A 2-1 or 2-3 accept (mission 3 or 5) waits until rank 2's bar (`bot_mission.cpp:365-378`): rank 1 is not ready, rank 2 needs `pointsFor` of 9 crystals (672) or 42 crystals (3204), and a higher rank skips the point check. While the accept is not ready, stage (b) keeps farming crystals.
- At the fork, `nextFact` (`bot_mission.cpp:489`) scores the two opening talks and returns only the sooner one (`legScore`, `bot_mission.cpp:463`). Holding the count scores 0, standing in `hintZone` scores 1, a loaded zone with no item (Vatgit) scores 2, a loaded zone that still needs a drop scores 3, an unloaded no-item zone scores 6, and an unloaded drop scores 9. A tie keeps the earlier chain index. The score item is not a trade: `fork != 0` is never traded (`bot_mission.cpp:1909`). The choice is logged once: `bots: <name> mission leg <item or 0>` (`bot_mission.cpp:1851-1855`).
- A turn-in that is holding its item logs `bots: <name> mission has <item id>` once (`bot_mission.cpp:1856-1860`). Accepts still log `bots: <name> mission accepted <nation> <id>` (`bot_mission.cpp:645`).
- Quiet steps (fossil rock, refiner output lever, telepoint trade) wait `kEventWait` and retry. They do not stop with `event not started` (`bot_mission.cpp:1289-1295`).
- The mythril seam's expected cutscene is 43. Cutscenes 47 (pick breaks), 51 (sharp stone), 53 (bag full), and 32 are finished with the same option instead of `cutscene unknown` (`bot_mission.cpp:1225-1233`). The lid's 20 and 21 are the same. Finish does not read the option (`Mythril_Seam.lua:39-47`).
- `Kind::Wait` logs `bots: <name> mission waiting on battlefield` once and returns before `dropSide` (`bot_mission.cpp:1841-1849`). The trip stays up, so rank farming does not start, and nothing travels to Horlais Peak (139), Waughroon Shrine (144), or Balga's Dais (146).
- `Kind::Nm` camps with the existing `goTo` plus `focusTarget` (`bot_mission.cpp:1644`). The farm index skips Notorious and `0,0` spawns, so these mobs are not looked up there. A real player within 6 yalms of the camp or the mob, or a claim or swing from outside the party, clears `focusTarget` and walks about 20 yalms off, even when `INTERACTIONS` is off (`bot_mission.cpp:1659-1671`). That yield is logged once: `bots: <name> mission yields camp`.
- `Kind::Shop` talks to Boytz, then buys with `0x083` (`bot_mission.cpp:1728`). The price is the shop container's quantity. Up to 3 pickaxes. Gil is inventory slot 0. A shop that opened without a pickaxe logs `bots: <name> mission blocked: 605 has no player source` and stops. A shop that did not open is retried. Short gil is `mission stopped: short on gil`, a one-minute stop, not "no player source".
- Parana Shield does not stack (`sql/item_basic.sql` stack size 1 for 12298). `sendTrade` (`bot_mission.cpp:678`) fills one packet slot per inventory slot until the count is met.
- Lots include 12298 and 16509 (`bot_mission.cpp:549`). `shortOf` checks Farm and Nm facts for the current mission past mission 2 (`bot_mission.cpp:552`).

## Player sources

Nothing is granted. Each item is a packet a player can send.

**Parana Shield 12298** (San d'Oria's Windurst-first leg, two of them). Not in `sql/mob_droplist.sql` and not a shop item. Zhuu Buxu the Silent drops it at `always` (`data/zones/giddeus/mobs.yaml:964-967`). `always` is 1000, 100% (`data/enums/drop_rate.yaml:15`). Notorious, own spawn `17371143`, region `n_7`, level 16, respawn 300 seconds (`mobs.yaml:939-961`, `mobs.yaml:998-1000`). No lottery script and no placeholder. The cutscene NPC of the same name is not the spawn. The party kill credits members in the zone (`src/map/lua/luautils.cpp:4231`).

**Aspir Knife 16509** (Bastok's Windurst leg, one). Same treatment. Eyy Mon the Ironbreaker, `always` (`data/zones/giddeus/mobs.yaml:143-146`), spawn `17371142`, region `n_6`, level 16, respawn 300 (`mobs.yaml:118-140`, `mobs.yaml:994-997`).

**Warchief Vatgit** (Bastok and Windurst San d'Oria legs). Not an item and not a BCNM. `onMobDeath` sets mission status 4 to 5 (`scripts/missions/bastok/2_3_1_The_Emissary_Sandoria.lua:62-66`, and the Windurst mirror). Spawn `17350665`, region `c_9`, notorious, respawn 600, steal beastcoin, no drop (`data/zones/ghelsba_outpost/mobs.yaml:927-951`, `mobs.yaml:1016-1019`). The camp is the region centroid, not a new path.

**Mythril sand 599** (San d'Oria's Bastok leg and Windurst's Bastok leg, one). Not a HELM yield. `scripts/globals/hobbies/helm/data.lua` mining tables list ores, including mythril ore, and do not list `ONZ_OF_MYTHRIL_SAND`. No HELM row was added. Not in `sql/mob_droplist.sql`. The player path is the Palborough refiner:

1. Grohm gives 3 pickaxes (605) in cutscene 423, or 425 if `Option` is 1 because the bag was full (`scripts/missions/sandoria/2_3_1_Journey_to_Bastok.lua:30-32`, `81-91`).
2. A broken pickaxe is replaced at Boytz in Bastok Mines, a real vendor: pickaxe, 200 gil, shop slot 3 (`scripts/zones/Bastok_Mines/npcs/Boytz.lua:12`).
3. Trade a pickaxe to the Mythril Seam. `math.randomInt(1, 100) <= 47` starts cutscene 43 and the finish gives mine gravel 597; otherwise cutscene 47 breaks the pickaxe (`scripts/zones/Palborough_Mines/npcs/Mythril_Seam.lua:13-26`, finish `39-47`).
4. Trade the gravel to the lid `_3za`. The trade sets `refiner_input` and starts event 19 (`scripts/zones/Palborough_Mines/npcs/_3za.lua:10-19`).
5. Lever `_3z8` moves `refiner_input` onto `refiner_output` and starts event 17 (`scripts/zones/Palborough_Mines/npcs/_3z8.lua:10-16`).
6. Lever `_3z9` gives one mythril sand when `refiner_output > 0` and the bag has a free slot. No cutscene (`scripts/zones/Palborough_Mines/npcs/_3z9.lua:12-19`).

`refiner_input` and `refiner_output` are read with `getCharVar` and no mission prefix. `Option` and `Rock` are `Mission[<nation>][<mission>]Option` and `Rock` (`scripts/globals/interaction/mission.lua:40`, `container.lua:167-168`).

**Faded crystal 613** (Bastok 2-1). Not a mob drop. Cid's cutscene 505 gives one crystal 4096-4103 (`scripts/missions/bastok/2_1_The_Crystal_Line.lua:138-144`). Any La Theine telepoint trade of one of those crystals gives the faded crystal and does not open a cutscene (`scripts/zones/La_Theine_Plateau/npcs/Telepoint.lua:11-21`). Cid 506 takes it. Naji's 711 does not complete the mission; Ayame's 712 does.

**Bronze sword 16535** (San d'Oria 2-1) is the sword the instructor cutscene gives, then traded to Ruillont. Ruillont is status 7 only, so the La Theine instructors are not skipped.

**Lapis coral** is the fossil rock whose id offset matches `Mission[2][3]Rock` (0 through 7). The first eight Fossil Rock NPCs are `17588738` through `17588745` (`data/zones/maze_of_shakhrami/npcs.yaml`). `examineRock` sets status 4 and gives the key item with no cutscene (`scripts/missions/windurst/2_1_Lost_for_Words.lua:35-46`). Nanaa Mihgo 165 requires option 1 (`2_1_Lost_for_Words.lua:200-208`).

Windurst's two 2-3 legs are mythril sand against a Vatgit kill. Windurst does not use Parana Shields. The sooner-leg rule uses each nation's real requirement.

## Key off

`MISSION_ABROAD` false, or `MISSIONS` or `MISSION_RANK` false: `chainFor` walks the 1-1 through 1-3 facts only (`bot_mission.cpp:441-460`). 2-1 and 2-3 steps are not started. An open mission cutscene is still cancelled with option `1<<30` when `MISSIONS` is off (`bot_mission.cpp:60`, `bot_mission.cpp:1171-1178`). Turning only `MISSION_ABROAD` off does not add a second cancel path. A 2-1 or 2-3 accept that is short of its bar is not offered, so the rank runner still runs.

## Not confirmed

- This tree was not compiled, and the client was not launched. `travel()` and a zone-in were not executed.
- Heavens Tower cutscene 42 is the zone-in for San d'Oria's Windurst leg at status 3 and Bastok's at status 2 (`scripts/missions/sandoria/2_3_2_Journey_to_Windurst.lua:68-86`, `scripts/missions/bastok/2_3_2_The_Emissary_Windurst.lua:90-108`). `onEventUpdate` calls `updateEvent`. The runner sends `0x05B` with option 0 and does not send `0x05C`. The finish does not read the option. Whether the status advances without the update packet was not run. Whether `travel()` fires `onZoneIn` for a bot already standing in Heavens Tower was not run.
- The NM camp is the region polygon's centroid. `Spawn()` picks a point inside the region, which can differ. The mob id is the yaml spawn.
- An invisible character cannot trade. The trade packet returns before the NPC takes the items.
- Boytz's shop price is whatever `Container` reports after the talk. 200 gil is the script's stock line, not a price typed into the packet.
