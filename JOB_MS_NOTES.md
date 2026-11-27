# Job MS notes

Stage (a) only: key bots (Keystone or JP, `endgameBot`) do nation missions 1-1, 1-2, and 1-3 by client packets. The chain stops once mission id 2 is complete. Rank points, abroad, the later BCNMs, and the run to rank 6 are not in this stage. No Zilart runner. Trust ciphers are not part of 1-1 through 1-3; a completing talk is still sent when the bag is full, and a full bag only delays a farm trade because the axe, scales, or fetiches have to be in the inventory before that trade is ready.

`MISSIONS` defaults to false (`settings/bots.lua.example:142`, `bots.h:178-180`). Off: `onMission` (`bot_mission.cpp:1517`) drops a trip and returns. If a cutscene is already open on that trip, `missionFinish` (`bot_mission.cpp:974-981`) sends event-finish option `1<<30` (`bot_mission.cpp:51`) and drops the trip, so the bot is not left in the cutscene. With no trip, `missionFinish` returns and `finishEvent` is unchanged. Bots that are not key bots never keep a trip.

This tree was not compiled.

## What changed

- `tools/build_missions.py` reads the server Lua, NPC yaml, `item.lua`, `key_item.yaml`, and `zone_settings.sql`. `python -I tools/build_missions.py /home/cocien/src/server-ref` writes `bot_mission_data.h`. The header is generated; the step order is the hand-written chains in `bot_mission.cpp:54-76`.
- `bots.h:557-602` is the trip. `bots.h:687-688` hangs it on the bot. `bots.h:929-933` declares the runner, the cutscene claim, the farm lookup, and `missionBot`.
- `bot_mission.cpp` walks, talks (`0x01A`), trades (`0x036`, up to four item slots for Fetichism), registers Save the Children (`0x05C`, Mode 1, EndPara 1), and finishes cutscenes (`0x05B`).
- `bot_ai.cpp:3194` stores the mob id on the farm index. `bot_ai.cpp:5173` `missionFarmSpot` uses that cache and skips the solo level window. `bot_ai.cpp:5468` `missionBot` is the online-bot lookup for the party.
- `bot_ai.cpp:6637` claims a mission cutscene after the hourglass claim and before `finishEvent`. A bot with no hourglass trip is not cancelled by the hourglass claim.
- `bot_ai.cpp:7299` runs the trip just after the hourglass trip, on the same real-player flag.
- `bot_ai.cpp:7391` treats `bot.mission` like `bot.hourglass` on the empty-zone idle return, so a trip can still walk and a follower can still follow.

A real player in the party keeps the trip and returns, so the bot follows instead of walking to a guard. A real player within 6 yalms of the NPC, or a real player on battlefield menu 32000 or within 6 yalms of Hut Door, waits up to 60 seconds and then backs off for a minute with no "stopped" line. Another bot party within 6 yalms is queued, not backed off. The party is not left.

Logs, and only when this trip sees the change: `bots: <name> mission accepted sandoria 0` (`bot_mission.cpp:464`) and `bots: <name> mission complete sandoria 0` (`bot_mission.cpp:469`). The nation word is `sandoria`, `bastok`, or `windurst`. The number is the mission id. A character who already had the mission does not log an accept. Failures log `bots: <name> mission stopped: <reason>` and try again in one minute (`no path`, `NPC not found`, `event not started`, `cutscene <id> unknown`). No loaded farm mob logs once: `bots: <name> mission waiting on farm <item>`.

## Q4, Save the Children win option

Send option 0.

`BattlefieldMission:onEventFinishWin` (`scripts/globals/battlefield.lua:1488-1497`) grants a title and optional XP. It does not read `option`. The mission handler (`scripts/missions/sandoria/1_3_Save_the_Children.lua:151-156`) grants the Orcish Hut Key and sets status 3 when `battlefieldWin` is Save the Children. It does not read `option`. `kWinOption` is 0.

`scripts/tests/missions/sandoria.lua:85` passes `finishOption = 2`. That is the test helper's choice. The server functions above do not branch on it.

Registration is the other packet. `redirectEventUpdate` treats option 0 or 255 as cancel (`battlefield.lua:800-801`). The entry update is `0x05C` with EndPara 1: arena in the low nibble, menu index in bits 4-8. Save the Children is index 0, area 1 (`scripts/battlefields/Ghelsba_Outpost/save_the_children.lua:18-24`). The registrant's own 32000 is claimed in `missionFinish` (`bot_mission.cpp:1000-1016`). A follower's 32000 is left for `answerEntry`. Followers get Hut Door's id written onto `entranceId` so `followIn` still has the door after the leader has left menu 32000.

## Missions

Gate guards are chosen once per trip: same zone by distance, otherwise 100000, plus 100000 when the zone is not this process, minus 20000 for the home guard (Ambrotien, Rashid, Rakoh Buuma). List menus exist only after 1-1, because the first interaction replaces the guard's trigger until 1-1 is done.

San d'Oria. Accept 1-1 is option 0 on Ambrotien 2000 (`1_1_Smash_the_Orcish_Scouts.lua:35`, `:59`); Endracion and Grilau use 1000. The axe trade is 2020 / 1020 (`:120`, `:129`). The finish does not read the option (`:41-44`). 1-2 accept is option 101 (`1_2_Bat_Hunt.lua:24`). Tombstone Upper is cutscene 4 (`:100`). The scales trade is 2023 / 1023 (`:123`, `:132`). 1-3 accept is option 102 (`1_3_Save_the_Children.lua:30`). Arnau is 693 while status is under 2 (`:98`). The fight is status exactly 2. Hut Door 55 at status 3 deletes the key (`:176`). The guard finish is Ambrotien 2004 / the others 1004 (`:207`, `:214`) and does not read the option (`:36-44`).

Bastok. The design text that Rasmus gives the Zeruhn Report does not match the Lua. Rasmus plays 120 and that finish does nothing (`1_1_The_Zeruhn_Report.lua:139`). Makarim 121 gives the key item (`:130`, finish `:146-148`). Naji 710 turns it in (`:102`). The runner talks to Makarim, then Naji. 1-2 accept is option 1 (`1_2_A_Geological_Survey.lua:21`). Cid 503 gives the blue tester (`:118`); the red tester completes on Cid 504 (`:116`). The geyser is Dangruf Wadi trigger area 1, event 10 (`zones/Dangruf_Wadi/Zone.lua:10`, `:39`). The bot walks to z+12 outside the cuboid, then into it, because the area fires on the crossing. 1-3 accept is option 2 (`1_3_Fetichism.lua:30`). One trade of all four fetiches plays 1008 (`:39`).

Windurst. 1-1 accept is option 1, not 0 (`1_1_The_Horutoto_Ruins_Experiment.lua:44`), on Janshura 83 (`:88`), and the same option on Zokima 96, Mokyokyo 118, and Rakoh 121. Hakkuru 90 at status 1 (`:175`), gate `_5c5` cutscene 42 at status 2 (`:206`), then the gizmo whose index is `Mission[2][0]RandomGizmo` (success cutscenes 48, 50, 52, 54, 56, 58 at `:229-264`). Hakkuru 94 at status 4 (`:311`). The Port Windurst Hakkuru used is the one at about (-111, -4, 102), not the cutscene-only spawn. 1-2 accept is option 1 on the list (`1_2_The_Heart_of_the_Matter.lua:48`). Apururu 137 (`:206`), Pore-Ohre 46 (`:239`), place cutscenes 58-63, gate `_5e9` 44 when `OrbsPlaced` is 6 (`:349`), collect cutscenes 46-51, East Sarutabaruta zone-in 48 (`:377`), Apururu 143. Zone and cutscene together tell Pore-Ohre's 46 from a collect 46, and the zone-in 48 from a collect 48. 1-3 accept is option 2 (`1_3_The_Price_of_Peace.lua:27`). Leepe-Hoppe 140 (`:149`), Laa Mozi 45 (`:181`), Ghoo Pakya 49 (`:180`), Waters trigger area 1 event 146 (`:210`; the cuboid is `zones/Windurst_Waters/Zone.lua:9`), then the guard finish Janshura 114 (`:231`), Zokima 116 (`:243`), Mokyokyo 148 (`:256`), Rakoh 154 (`:268`). Those finishes do not read the option.

## Not confirmed

- `travel()` while already in East Sarutabaruta still runs `onZoneIn` and plays cutscene 48. That is the same request the hourglass errand uses for Xarcabard. It was not executed here.
- The `0x05C` position is Hut Door's entity position. A client DAT may name a different arena point. `fight()` walks from wherever that packet lands to the three orcs.
- An invisible character cannot trade (`0x036` returns before the NPC is offered the items). That shows up as `event not started`.
- A trigger-area step depends on the path actually crossing the cuboid edge.
- The three nations run at the same time. A server-log step that only sees new lines can miss a Bastok or Windurst line that already scrolled past while the Sandy steps were waiting. `JOB_MS_TEST.json` keeps Sandy 1-1 through 1-3 in order and marks the other two nations `on_fail: continue` for that reason.

## Build fixes

`CCharEntity` stores allegiance on `profile.nation` (`/home/cocien/src/server-ref/src/map/entities/char_entity.h:108`, inside `profile_t` at `:106`, the object at `:404`). The type is `xi::Nation`, underlying `uint8_t` (`data/enums/nation.yaml`: sandoria 0, bastok 1, windurst 2). `nationId` (`bot_mission.cpp:87-89`) returns `static_cast<uint8>(PChar->profile.nation)`, the same cast as `nationRank` (`bot_hourglass.cpp:146`).

`kFacts` initialized `uint16_t items[4]` and `uint8_t counts[4]` with a second pair of braces. The inner list is the initializer of the first element, and a `uint16_t` cannot be initialized from a brace list. That is the error at `bot_mission_data.h:231`. `items_of` (`tools/build_missions.py:553-563`) now writes one pair, `{16656, 0, 0, 0}`. Regenerated with `python -I tools/build_missions.py /home/cocien/src/server-ref`. `bot_mission.cpp` and `bot_ai.cpp` then compiled with the server's `c++ -std=c++23 -Werror` command. The game was not launched.
