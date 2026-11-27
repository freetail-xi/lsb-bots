# Job MD notes

Stage (d). `MISSION_BCNM` registers the rank 2–3 battlefields, the party fights with the existing combat, and the win cutscene is finished so 2-3 can complete. The same runner is Save the Children. Qu'Bia and the Shadow Lord are not rows yet: a later stage adds a `kCircles` row and chain facts.

The tree was not compiled and the client was not launched.

## Switch

`settings/bots.lua.example:147` adds `MISSION_BCNM = false`. `bots.h:207-211` `missionBcnmOn()` is `MISSIONS` and that setting. It does not require `MISSION_RANK` or `MISSION_ABROAD`. The 2-3 facts are in the abroad chains, so those fights are walked only when `MISSION_ABROAD` is also on. Save the Children is in the 1-3 chain and is walked whenever `MISSIONS` is on.

Off (`bot_mission.cpp:1716-1725`, `2149-2171`, `2564-2572`):

- No entrance talk is sent. An open menu 32000 is ended with option 0, which `redirectEventUpdate` treats as cancel (`scripts/globals/battlefield.lua:800`).
- Sandy 1-3 walks to Hut Door and logs `bots: <name> mission waiting on battlefield` once. It does not enter. `JOB_MS_TEST.json` therefore does not reach `mission complete sandoria 2` unless this switch is on.
- A 2-3 leg stays on its `Kind::Wait` fact, logs that same line, and does not path into Horlais, Waughroon, or Balgas.
- A fight already in progress (`PBattlefield` set) keeps going. An open 32001, 32002, 32003, 32004, or 32005 is still finished (`bot_mission.cpp:1701`).

## What changed

- `bots.h:207-211` the switch. `bots.h:616` `bcnmLogged`. `bots.h:722-725` the loss window and the rest, on the bot so a trip reset does not forget them.
- `bot_mission.cpp:111-114`, `124-127`, `141-145` the post-win talks, after each `Kind::Wait`. The header was regenerated (`147` facts). It was not edited by hand.
- `bot_mission.cpp:762-779` `sendRegister`. `0x05C`, Mode 1, `EventPara` 32000, `EndPara = (menu << 4) | area` (`:774`). Menu index is 0 for every row below.
- `bot_mission.cpp:1233-1254` `kCircles`. Stage (e) adds a row here. Rules are status equal, status at least, current mission plus a key item, or a completed mission. Nation 255 is the character's own nation.
- `bot_mission.cpp:1549-1619` the walk. Ghelsba uses `goTo` (a normal zone). Horlais, Waughroon, and Balgas `travel()` only as far as the parent, then `0x05E` (`sendZoneLine`, `:1549`). `travel()` is unchanged and is not aimed at zones 139, 144, 146, 165, or 206.
- `bot_mission.cpp:1701-1781` win, loss, phase cutscenes, and the registration reply.
- `bot_mission.cpp:2113-2236` the fight, the loss exit, and the entrance checks. Those checks run only after `approachCircle` has arrived.
- `bot_ai.cpp:778-785` `followIn` does not talk a member in when `missionHoldsEntry` (`bot_mission.cpp:1656`) says the entry rule fails. `bot_ai.cpp:6550-6558` finishes a result cutscene that opens while the bot is dead.

`<leader>` and `<party>` are both the party leader's character name (`bot_mission.cpp:1709`, `:1749`).

## Battlefields

Win option is 0. `Battlefield:onEventFinishWin` (`scripts/globals/battlefield.lua:952-968`) and `BattlefieldMission:onEventFinishWin` (`:1488-1498`) do not read it. Each mission's 32001 handler checks `battlefieldWin` and the status, not the option. The runner sends 0 at `bot_mission.cpp:1714` (`ms::kWinOption`).

Loss is 32002, also option 0. `onEventFinishLeave` (`battlefield.lua:980-982`) calls `leaveBattlefield(1)` and does not read the option. That leave code is the normal exit. If the status is already `LOST` and 32002 has not opened, the bot talks to the nearest stored Burning Circle and finishes 32003 with option 4 (`bot_mission.cpp:2079-2110`). `onEventFinishExit` (`battlefield.lua:984-988`) leaves only when the option is 4. Ghelsba has no Burning Circle; it waits for 32002.

32004 and 32005 are finished with option 0. `onEventFinishBattlefield` (`battlefield.lua:990-991`) is empty, so a later two-phase fight is not ended as an unknown cutscene.

The target is the first living enemy on `PBattlefield` (`bot_mission.cpp:2138`). Area-1 mob ids are not hardcoded. The tick is given back to the existing combat once `focusTarget` is set.

A loss logs `bots: <leader> lost <name>`, camps for 60 seconds (`0x0E8` On, `bot_mission.cpp:3467-3483`), and counts for every bot in the party. Three losses of that battlefield id inside an hour (the first try and two retries), measured from the first of them, drop the trip until an hour after that first loss. A win clears the window.

The party does not register while a same-nation member's next fact is still an earlier step (`pickActor` keeps the earliest fact). A member who fails the rule waits outside and does not `followIn`. Other-nation members enter only when the helper rule matches; otherwise they wait outside and do not talk on the leader's nation (`bot_mission.cpp:2238`, the `partyAllows` branch in `onMission`). The scripts set no minimum, and solo is allowed, so `minPlayers` is 1. Registration waits while a cleared member is still outside (up to 60 seconds) and will not enter when fewer than `minPlayers` cleared members are in the zone. A level above `main.MAX_LEVEL`, or `xi::StatusEffect::LevelSync` on anyone in the party, blocks the talk. `rejectLevelSyncedParty` (`battlefield.lua:1372-1386`) refuses the menu when anyone in the alliance is synced.

Real players, checked only at the entrance: do not register while one is on menu 32000 or inside any battlefield of that zone (`realInside`, `:1475`). Do not take the last free area while one is within 20 yalms (`chooseArea`, `:1511`). Ghelsba's single area is that last area, so a real player within 20 yalms blocks it. A real player within 6 yalms of the door still uses the existing wait.

### Save the Children

Id 32. Zone 140, Hut Door `17350951` at (-165.357, -11.672, 77.771). `scripts/battlefields/Ghelsba_Outpost/save_the_children.lua:8-24`. Index 0, fixed area 1, so `EndPara` is 1. Registrant: San d'Oria mission 2, status exactly 2. Helper: that mission completed, or status at least 2. Other nations have no Sandy mission 2, so they cannot enter. `travel()` to the door is allowed. Log name `save the children`.

### Rank 2, Horlais

Id 0 (`RANK_2_MISSION_1`, `battlefield.lua:109`). Zone 139, `BC_Entrance` `17347120` at (-502.952, 158.290, -212.555). `scripts/battlefields/Horlais_Peak/rank_2_mission.lua:6-27`, index 0. Parent is Yughott 142, zoneline `z3y8` from (443.240, -43.033, 169.684) (`data/zones/yughott_grotto/zone.yaml:35-38`). `0x05E` `RectID` is that fourcc, little-endian, as `packZoneLineId` (`src/map/data/datasets/zones/settings/dataset.cpp:47-59`). Registrant: Bastok mission 8 or Windurst mission 8, status at least 9. Helper: that, or own mission 5 completed. First free area of the handler's max (the zone default is 3, `battlefield.lua:65-75`). Log name `rank 2 horlais`.

### Rank 2, Waughroon

Id 64 (`battlefield.lua:138`). Zone 144, `BC_Entrance` `17367784` at (-339.601, 104.304, -260.341). `scripts/battlefields/Waughroon_Shrine/rank_2_mission.lua:8-28`, index 0. Parent is Palborough 143, zoneline `z3z2` from (117.365, -43.612, -140.074) (`data/zones/palborough_mines/zone.yaml:17-20`). Registrant: San d'Oria mission 8 or Windurst mission 9, status at least 10. Helper: that, or own mission 5 completed. Log name `rank 2 waughroon`.

### Rank 2, Balgas

Id 96 (`battlefield.lua:162`). Zone 146, `BC_Entrance` `17375822` at (298.946, -124.124, 341.304). `scripts/battlefields/Balgas_Dais/rank_2_mission.lua:8-27`, index 0. Parent is Giddeus 145, zoneline `z412` from (-139.999, -7.532, -300.329) (`data/zones/giddeus/zone.yaml:17-20`). Registrant: San d'Oria mission 9 or Bastok mission 9, and the Dark Key (key item 34). The script does not check status. Helper: that, or own mission 5 completed. The key is the one Kupipi already gives on the existing 242 step. Nothing is granted. Log name `rank 2 balgas`.

## After the win

These talks were not in the chains. Their finishes do not read the option, so the runner sends 0. The shell's `mission:complete` is what logs `mission complete <nation> 5` and applies rank 3 (`scripts/missions/sandoria/2_3_0_Journey_Abroad.lua:19-24` and the matching Bastok and Windurst shells). The leg's own complete puts the character back on mission 5, which does not log.

- San d'Oria, Balgas. 32001 sets status 9 and gives the Kindred Crest (`2_3_4_Journey_to_Windurst2.lua:25-33`). Mourices 467 (`:80`, finish `:87-93`) completes the leg. Halver 507 (`2_3_0_Journey_Abroad.lua:112`, finish `:142-145`) needs the Kindred Report.
- San d'Oria, Waughroon. 32001 sets status 11 (`2_3_3_Journey_to_Bastok2.lua:119-127`). Savae 207 (`:89`, finish `:96-102`). Then the same Halver 507.
- Bastok, Balgas. 32001 sets status 9 and deletes the Dark Key (`2_3_4_The_Emissary_Windurst2.lua:27-34`). Melek 66 when the crest is held (`:116-117`, finish `:124-130`). Naji 714 when the report is held (`2_3_0_The_Emissary.lua:102`, finish `:127-130`).
- Bastok, Horlais. 32001 sets status 10 (`2_3_3_The_Emissary_Sandoria2.lua:62-68`). Helaku 545 when the crest is held (`:79-80`, finish `:91-97`). Then the same Naji 714.
- Windurst, Horlais. 32001 sets status 10 and deletes the Dark Key (`2_3_3_The_Three_Kingdoms_Sandoria2.lua:61-68`). Kasaroro 551 (`:84`, finish `:91-97`). Kupipi 101 at mission 5 status 11 with the report (`2_3_0_The_Three_Kingdoms.lua:119`, finish `:153-156`).
- Windurst, Waughroon. 32001 sets status 11 (`2_3_4_The_Three_Kingdoms_Bastok2.lua:95-102`). Patt-Pott 257 (`:54`, finish `:72-78`). Then the same Kupipi 101.

Kupipi 246 and the other status-9 flavour lines are not in the chain. Mourices 467 and Melek 66 are the completes.

## Not confirmed

- The manager has not compiled this tree, and the client was not launched. `travel()`, `0x05E`, and `0x05C` were not executed.
- The registration log and the menu close assume `PBattlefield` is set before `sendRegister` returns, which is what the existing Ghelsba path assumed. If the entry update is deferred, the menu is closed without a battlefield and the bot tries again.
- Which stored Burning Circle belongs to which area was not checked. The loss walk picks the closest of the three.
- Whether 32002 always opens on a loss was not watched. The exit talk is only the fallback.
- `xi::StatusEffect::LevelSync` follows the `level_sync` key in `data/status_effects.yaml` the same way `Healing` follows `healing`. No generated status-effect header was in the tree to check the spelling.
- Stage (c)'s unconfirmed items (Heavens Tower, the refiner, the shields) are unchanged.
