# Job ME notes

Stage (e). `MISSION_TO_RANK6` walks 3-1, 3-3, Magicite, 5-1, and 5-2 on top of the abroad chain, and stops when 5-2 is complete. Rank 6 is that complete. No Zilart runner is started.

The header was regenerated with `python -I tools/build_missions.py /home/cocien/src/server-grokbuild` (244 facts). It was not edited by hand. The tree was not compiled and the client was not launched.

Current mission scripts win where they differ from `MR_DESIGN.md`. There is no Kipling NPC in this server tree. The rank-6 reward is the 5-2 finish below.

## Switch

`settings/bots.lua.example:153` adds `MISSION_TO_RANK6 = false`. `bots.h:227-231` `missionToRank6On()` is `MISSION_ABROAD` and `MISSION_BCNM` and that setting. `missionAbroadOn()` already requires `MISSIONS` and `MISSION_RANK`.

On (`bot_mission.cpp:161-232`, `571-578`): `chainFor` walks `kSandyRank6`, `kBastokRank6`, or `kWindyRank6`. Those arrays are the abroad steps plus 3-1 through 5-2.

Off:

- `chainFor` stays on the abroad chain, or the 1-x chain when `MISSION_ABROAD` is off. The new facts are in the header and are not walked.
- An in-progress trip retargets to whatever `nextFact` returns on the chain that is on. There is no second cancel path.
- A cutscene that is already open is still finished. `MISSIONS` false still ends it with option `1 << 30` and drops the trip (`bot_mission.cpp:1934-1950`).

## What changed

- `bots.h:227-231` the switch. `settings/bots.lua.example:153` the example line. `settings/bots.lua` was not edited.
- `bot_mission_data.h` `Kind::Slay` (16) and `Fact::statusGe`. Gate 6 is the Oztroja day, gate 7 is the Qulun door. Both stay open in `gateOpen` (`bot_mission.cpp:419-421`) so `ready()` keeps the step current. The day and the key items are checked in `walkNpc`.
- `bot_mission.cpp:472-498` an accept also requires the bar for missions 10, 12, 13, and 15. Magicite (13) and 5-1 (14) require that rank exactly, because the scripts check `getRank() == 4` and `getRank() == 5`. Mission 14 has no crystal row in `scripts/globals/missions.lua:754-772`, so it has no point check. Mission 15 uses 44 crystals only while the rank is still 5.
- `bot_mission.cpp:515-523` `statusGe`, and cs 60 needs all three stone key items (14, 15, 16).
- `bot_mission.cpp:727` the Delkfutt Key (item 549) is lotted with the other mission drops.
- `bot_mission.cpp:828-832` after `mission complete`, mission 15 at rank 6 logs `bots: <name> rank 6`.
- `bot_mission.cpp:1418-1427` Qu'Bia and the Shadow Lord in `kCircles`. `facts` is three slots. Only `nFacts` are scanned, so the unused third slot on the older rows is not treated as San d'Oria 1-1.
- `bot_mission.cpp:1430-1456` and `:1825-1874` `approachMap`. Throne Room and Qu'Bia are reached by the parent zoneline (`0x05E`). `travel()` is not aimed at zones 165 or 206.
- `bot_mission.cpp:2042-2050` Throne Room cs 7 is finished with option 0 while mission 15 is status 3 and `Mission[<nation>][15]PostBattle` is 1.
- `bot_mission.cpp:2133-2156` the Qulun stop and the Oztroja day wait. `bot_mission.cpp:2219-2254` a battlefield zone-in does not `travel()`.
- `bot_mission.cpp:2753-2843` Copper Quadav. `Kind::Slay` sets the farm act and returns the tick to the existing combat (`:2974`, `:3044`).

## San d'Oria

Mission ids are the log ids. Accepts are the gate-guard list. Finishes send option 0 unless a line below says the script reads it.

### 3-1 Infiltrate Davoi (mission 10)

`scripts/missions/sandoria/3_1_Infiltrate_Davoi.lua`. The first clear is the path below. The block-code repeat is only in the `hasCompletedMission` section and is not walked.

- List option 110.
- Chateau door `_6h0` cs 553 at status 0. Sets status 2.
- Davoi zone-in cs 116 at status 2. Sets status 3. The stand point is Quemaricond.
- Quemaricond cs 117 at status 3. Gives `ROYAL_KNIGHTS_DAVOI_REPORT` (key item 237).
- `_6h0` cs 554 at status 4 while the report is held. Completes and deletes the report.

Guard lines 2029 and 1029 have no finish and are not walked.

### 3-3 Appointment to Jeuno (mission 12)

`scripts/missions/sandoria/3_3_Appointment_to_Jeuno.lua`.

- List option 12. Rank 3 and the 48-crystal bar (`missions.lua:761`).
- Halver cs 508 at status 0. Sets status 2. No letter yet.
- Great Hall `_6h4` cs 537 at status 2. Gives `LETTER_TO_THE_AMBASSADOR` (key item 30).
- Nelcabrit cs 42 at status 3 while the letter is held. Sets status 4 and deletes the letter.
- Porphyrion, then the Delkfutt door. See the key below.
- Embassy `_6r5` cs 39 at status 5. Completes. Rank becomes 4.

Arsha 85, Chupaile 86, and Nelcabrit 140 have no progress finish and are not walked.

### 4-1 Magicite (mission 13)

`scripts/missions/sandoria/4_1_Magicite.lua`. Offered only at rank 4, with the 36-crystal bar.

- Embassy `_6r5` cs 130, option 0. Sets status 1 and gives the Archducal Audience Permit. Cancel does not start it.
- Audience chamber `_6r9` cs 128 at status 1. Sets status 2 and gives `LETTER_TO_ALDO` (key item 22).
- Aldo cs 152 at status 2 while that letter is held. Sets status 3, deletes the letter, and gives the Silver Bell (key item 45) if it is missing.
- Three stones at status 3, any order, each skipped once its key item is held. Optistone is Monastic Cavern cs 0 (key item 14). Orastone is Altar Room cs 44 (key item 16). Aurastone is Qulun Dome cs 0 (key item 15). See the door below.
- `_6r9` cs 60 at status 3 once all three stones are held. Deletes them, sets status 4, and gives the Airship Pass or 20000 gil.
- Nelcabrit cs 36 at status 4. Completes. Rank becomes 5, with `MESSAGE_TO_JEUNO_SANDORIA` (key item 69).

### 5-1 The Ruins of Fei'Yin (mission 14)

`scripts/missions/sandoria/5_1_The_Ruins_of_FeiYin.lua`. The offer section requires rank 5 exactly (`:41-44`). No crystal bar.

- List option 14. Begins, sets status 9, deletes the Jeuno message.
- Halver cs 533 at status 9. Gives the New Fei'Yin Seal (key item 72) and sets status 10.
- Fei'Yin zone-in cs 1 at status 10. Sets status 11. The stand point is the Qu'Bia zoneline in Fei'Yin.
- Qu'Bia. See the fights.
- Halver cs 534 at status 12 while the Burnt Seal (key item 73) is held. Completes.

The chateau zone-in cs 509 and the later Curilla, Rahal, and Halver flavour are not walked.

### 5-2 The Shadow Lord (mission 15)

`scripts/missions/sandoria/5_2_The_Shadow_Lord.lua`. Rank 5 with the 44-crystal bar (`missions.lua:763`). A higher rank skips the points, matching `getMissionMask`.

- List option 15. `begin` does not set a status (`:24-27`).
- Halver cs 546 at status 0. Sets status 1.
- `_6h0` cs 547 at status 1. Sets status 2.
- Throne Room `_4l1` cs 6 at status 2. Sets status 3. Entered by the zoneline, not `travel()`.
- Shadow Lord. See the fights.
- Throne Room zone-in cs 7 while status is 3 and `PostBattle` is 1 (`:115-121`). Sets status 4, clears `PostBattle`, and gives the Shadow Fragment (key item 74).
- Halver cs 548 at status 4 while the fragment is held (`:76-80`, finish `:104-108`). Completes, rank becomes 6, the fragment is deleted, and `hallEvent` is set. The Great Hall cs 61 that clears `hallEvent` is not walked.

`noteMission` logs `bots: <name> mission complete sandoria 15` and then `bots: <name> rank 6` (`bot_mission.cpp:828-832`).

## Bastok

### 3-1 The Four Musketeers (mission 10)

`scripts/missions/bastok/3_1_The_Four_Musketeers.lua`. This is a kill count, not a talk chain.

- List option 10.
- Iron Eater cs 715 at status 0. The finish sets status 1 only when the option is 0 (`:120-123`). The fact sends 0.
- Beadeaux zone-in cs 120 at status 1. Sets status 2 and `setPos(-297, 1, 96)`.
- Copper Quadav while status is at least 2 and below 22 (`:132-139`). Each credited death adds 1. Twenty credited deaths reach 22. `onMobDeath` fans out to alliance members in the zone, so one party kill counts for each of them. The camp is the `nw_1` centroid. The match string is `Copper Quadav` after replacing `_` in `CBaseEntity::name` (`bot_mission.cpp:2753-2778`). The spawn script name is `Copper_Quadav`.
- Pashhow zone-in cs 11 at status 22. Completes. Status 2 through 21 plays cs 10, which only `setPos`s, so the bot does not leave Beadeaux before 22.

### 3-3 Jeuno (mission 12)

`scripts/missions/bastok/3_3_Jeuno.lua`.

- List option 12.
- Lucius cs 322 at status 0. Sets status 1 and gives the letter. The option is not read.
- Goggehn cs 41 at status 1 while the letter is held. Sets status 2 and deletes the letter.
- Porphyrion and the Delkfutt door.
- Embassy `_6r2` cs 38 at status 3. Completes. Rank becomes 4.

Goggehn 66 and 139 are flavour and are not walked.

### 4-1 Magicite (mission 13)

`scripts/missions/bastok/4_1_Magicite.lua`. Rank 4 and the 36-crystal bar. The status numbers are not San d'Oria's.

- Door `_6r2` cs 129, option 0. Begins and gives the permit. Status stays 0. Cancel does not start it.
- `_6r9` cs 128 at status 0. Sets status 1 and gives the letter to Aldo.
- Aldo cs 152 at status 1. Sets status 2 and gives the Silver Bell.
- Stones at status 2. Same three NPCs as San d'Oria.
- `_6r9` cs 60 at status 2 once all three stones are held. Sets status 3.
- Goggehn cs 35 at status 3. Completes.

### 5-1 Darkness Rising (mission 14)

`scripts/missions/bastok/5_1_Darkness_Rising.lua`. Rank 5 exactly (`:40-43`).

- Naji cs 720, option 0, while no mission is active. Begins, deletes `MESSAGE_TO_JEUNO_BASTOK` (key item 70), gives the New Fei'Yin Seal, and sets status 10. Any other option sets status 8 and does not begin. The fact sends 0. The guard flavour 1007 is not talked first. List option 14 is only the decline recovery and is not in the chain.
- Fei'Yin zone-in cs 1 at status 10.
- Qu'Bia.
- Naji cs 722 at status 12 while the Burnt Seal is held. Completes.

### 5-2 Xarcabard, Land of Truths (mission 15)

`scripts/missions/bastok/5_2_Xarcabard_Land_of_Truths.lua`.

- List option 15.
- Karst cs 602 at status 0. Sets status 2.
- `_4l1` cs 6 at status 2. Same throne-room entry as San d'Oria.
- Shadow Lord, then cs 7, same as San d'Oria.
- Door `_6ld` cs 603 while the Shadow Fragment is held. The script does not check status. Completes. Rank becomes 6.

## Windurst

### 3-1 To Each His Own Right (mission 10)

`scripts/missions/windurst/3_1_To_Each_His_Own_Right.lua`.

- List option 10. The accept section also requires the mission not already completed.
- Kupipi cs 103 at status 0. Sets status 1 and gives the Starway Stairway Bauble (key item 36).
- Rhy Epocan cs 107 at status 1. Sets status 2.
- Hakkuru-Rinkuru cs 147 at status 2. Sets status 3.
- Castle Oztroja handle `_47b` cs 43 at status 3. Sets status 4. See the trap below.
- Rhy Epocan cs 114 at status 4. Completes.

Sibyl Guard lines and Kupipi 104 and 113 are flavour.

### 3-3 A New Journey (mission 12)

`scripts/missions/windurst/3_3_A_New_Journey.lua`.

- List option 12. The accept also gives `STAR_CRESTED_SUMMONS_1` (key item 158).
- Vestal Chambers `_6q2` cs 153 at status 0 while the summons is held. Sets status 1, deletes the summons, and gives the letter.
- Pakh cs 43 at status 1 while the letter is held. Sets status 2 and deletes the letter.
- Porphyrion and the Delkfutt door.
- Pakh cs 141 at status 3. Sets status 4.
- Embassy `_6r8` cs 40 at status 4. Completes. Rank becomes 4.

Kupipi 155 is flavour.

### 4-1 Magicite (mission 13)

`scripts/missions/windurst/4_1_Magicite.lua`. Rank 4 and the 36-crystal bar. Status numbers match San d'Oria.

- Door `_6r8` cs 131, option 0. Begins, sets status 1, and gives the permit.
- `_6r9` cs 128 at status 1. Sets status 2 and the letter to Aldo.
- Aldo cs 152 at status 2. Sets status 3 and the Silver Bell.
- Stones at status 3.
- `_6r9` cs 60 at status 3 with all three stones. Sets status 4.
- Pakh cs 37 at status 4. Completes. `MESSAGE_TO_JEUNO_WINDURST` is key item 71.

Pakh 50 at the offer is flavour and does not start the mission.

### 5-1 The Final Seal (mission 14)

`scripts/missions/windurst/5_1_The_Final_Seal.lua`. Rank 5 exactly (`:36-39`). This is not a gate guard.

- `_6q2` cs 166 while `MESSAGE_TO_JEUNO_WINDURST` is held, otherwise cs 190 (`:90-94`). Option 0 is required (`:21-26`). `begin`, status 10, and the New Fei'Yin Seal happen only then. The message is deleted even when the option is not 0, so the runner sends 0. The 190 fact is the retry once the message is already gone. Chain order is 166 then 190.
- Fei'Yin zone-in cs 1 at status 10.
- Qu'Bia.
- `_6q2` cs 192 at status 12 while the Burnt Seal is held. Completes.

### 5-2 The Shadow Awaits (mission 15)

`scripts/missions/windurst/5_2_The_Shadow_Awaits.lua`.

- List option 15. The accept also gives `STAR_CRESTED_SUMMONS_1`.
- `_6q2` cs 214 while the summons is held. Sets status 2 and deletes the summons. The script does not check status.
- `_4l1` cs 6 at status 2.
- Shadow Lord, then cs 7.
- Heavens Tower zone-in cs 215 at status 4, `ReturnCS` 0, while the fragment is held. Sets `ReturnCS` to 1 and does not complete. It is finished before cs 216 so an open 215 is not cancelled as unknown.
- `_6q2` cs 216 while the fragment is held. Completes. Rank becomes 6. `ReturnCS` is not required by that door.

Zubaba lines are flavour.

## The Delkfutt Key

Item 549, `DELKFUTT_KEY`, rare and ex. Porphyrion in Upper Delkfutt's Tower, spawn `17424429`, region `c_45`, level 36, respawn 600 (`data/zones/upper_delkfutts_tower/mobs.yaml:741-776` and `:988-991`). The drop is `always`, six times. It is not a shop item. The camp ends once key item 1111 exists. The party lots 549 (`bot_mission.cpp:727`). The trade fact requires the item. The talk fact is the path that already holds key item 1111. First ready fact wins, so the order is camp, trade, talk.

- San d'Oria door `_541` at status 4. Cs 0. Sets status 5 and gives the key item if it is missing. The embassy cs 39 is the complete. Nelcabrit 140 has no finish.
- Bastok door `_542` at status 2. Cs 1. Sets status 3. Embassy `_6r2` cs 38 completes.
- Windurst door `_540` at status 2. Cs 2. Sets status 3. Pakh 141 then sets status 4. Embassy `_6r8` cs 40 completes.

## The Oztroja trap

`scripts/zones/Castle_Oztroja/npcs/_47b.lua:12-47`. The handle is at (22.310, -1.087, -14.320), which is outside the trigger box. The bot stands at (19.8, -1.087, -14.0) and stops within 0.8, inside x (18, 21.6) and z (-15.6, -12.4), and still within 6 yalms of the handle.

`VanadielDayOfTheYear()` is `vanadiel_time::get_yearday()`, range 0 to 360 (`src/common/vana_time.h:152-158`). An odd day opens the brass door and does not play cs 43. The bot does not talk. It logs `bots: <name> mission waiting on oztroja trap` once and keeps the step (`bot_mission.cpp:2142-2150`). An even day opens the trap and, at mission 10 status 3 inside the box, plays cs 43.

`_47c` is not used. The floor-4 password door is a different door.

## Qulun Dome

`scripts/zones/Qulun_Dome/npcs/_440.lua:12-20`. The door at (60, 24, -2) messages and returns unless the player holds the Silver Bell (45), the Coruscant Rosary (46), and the Black Matinee Necklace (47). The Aurastone is at about (9.2, 22.6, -84.2), behind that door. `travel()` onto it would skip the door.

On the Aurastone fact (gate 7), before any movement: if the rosary or the necklace is missing, the bot logs `bots: <name> mission blocked: Qulun Dome door (needs Beadeaux quests)`, drops the trip, and waits an hour (`bot_mission.cpp:2135-2140`). It does not log `mission stopped`. It does not walk the Beadeaux quests. Those are a later job. The hour wait lets a later grant retry the same step. The Silver Bell is Aldo's earlier step and is not this check. When the rosary and the necklace are already held, the door does not block and `travel()` to the stone is the path.

## The Yagudo Torch

Orastone is a normal zone change into Altar Room (152). `travel()` to that Magicite NPC is the path. The Yagudo Torch chain (Paya-Sabya, Muckvix, key item 20, the Oztroja doors) is not walked, because that path is what a player uses to open doors `travel()` does not need.

## Fights

Same runner as rank 2. Win option is 0. Loss is 32002 option 0, or 32003 option 4 on the nearest stored Burning Circle. 32004 and 32005 are option 0, so the Shadow Lord's phase change is not ended as an unknown cutscene. Log names are `rank 5 qubia` and `shadow lord`. Solo is allowed. `minPlayers` is 1. Level cap is 0, which the runner treats as `main.MAX_LEVEL`. Menu index is 0.

### Qu'Bia, rank 5

Id 512 (`battlefield.lua:242`). Zone 206. `scripts/battlefields/QuBia_Arena/rank_5_mission.lua:11-31`. `requiredMissionStatus` is 11. `entryRequirement` is own mission 14 completed, or the New Fei'Yin Seal. The seal is still held at status 11 and is deleted on the win, when status becomes 12.

Registrant: own mission 14, status exactly 11. Helper: own mission 14 completed. Status 12 is neither, so a character who has won and not yet turned in the seal is not sent back in.

Entrance `BC_Entrance` `17621587` at (-213.708, -24.624, 20.092). Parent is Fei'Yin 204, zoneline `z5o2` from (244.965, -26.953, 59.998) (`data/zones/feiyin/zone.yaml:17-20`). Exits `17621588`, `17621589`, `17621590`.

The 32001 handler in each nation's 5-1 script gives the Burnt Seal and sets status 12 when `battlefieldWin` is 512.

### Shadow Lord

Id 160 (`battlefield.lua:190`). Zone 165. `scripts/battlefields/Throne_Room/shadow_lord_battle.lua:9-24`. No custom `entryRequirement`. `requiredMissionStatus` is 3. Time limit 30 minutes.

Registrant: own mission 15, status exactly 3. Helper: own mission 15 completed, or status at least 3.

Entrance `_4l1` `17453301` at (-115.849, -8.657, 0). Parent is Castle Zvahl Keep 162, zoneline `z4i2` from (-559.607, -72.731, 59.959) (`data/zones/castle_zvahl_keep/zone.yaml:19-22`). Exits `_4l2` `17453302`, `_4l3` `17453303`, `_4l4` `17453304`.

The Wait fact also requires `PostBattle` below 1 (`bot_mission_data.h`, the three `shadow lord` rows). The win sets `PostBattle` to 1 and does not set status 4, so the fight step drops out and the cs 7 zone-in becomes current. A bot already inside the Throne Room waits for cs 7 and does not zone again (`bot_mission.cpp:2225-2246`). If it is not open within 30 seconds, the trip stops with `event not started`.

Phase 1's death starts 32004 (`shadow_lord_battle.lua:58-64`). Phase 2 (`scripts/zones/Throne_Room/mobs/Shadow_Lord_Phase_2.lua`) is unkillable, with auto-attack, magic, and abilities off, and uses Implosion every 9 seconds (`:48-56`). `TAKE_DAMAGE` sets `[ShadowLord]Defeated` when the damage is at least his HP (`:15-21`). The battlefield tick then clears unkillable and sets HP 0 (`shadow_lord_battle.lua:95-113`). The existing combat is the damage. No weaponskill was added.

32001 at status 3, when `battlefieldWin` is 160, may `addMission` Zilart `THE_NEW_FRONTIER` (`5_2_The_Shadow_Lord.lua:135-149`). That mission is not walked. The same finish `setPos`s to (90.425, -5.749, 0.089) inside the Throne Room.

## Key off

`MISSION_TO_RANK6` false leaves 3-1 through 5-2 out of `chainFor`. Rank bars for 10, 12, 13, and 15 stay in `kBars` (`bot_mission.cpp:3191-3192`). That chase was already there from stage (b). With the switch off, no fact is ready for those missions, so a key bot at that rank still farms the bar and does not walk the new steps.

With the switch on, after mission 15 completes, nothing in the chain is ready. The trip drops. `rankBar` returns 0 because mission 15 is complete. Zilart mission 0 can already be on the character from the 5-2 win script. This runner does not accept it or walk it.

## Not confirmed

- The manager has not compiled this tree, and the client was not launched. `travel()`, `0x05E`, and `0x05C` were not executed.
- Whether the 32001 `setPos` to the same zone runs `onZoneIn` before the next tick. Cs 7 is claimed if it is already open, and the zone-in fact waits if the bot is already in the Throne Room.
- Whether `travel()` from Beadeaux into Pashhow sets the previous zone to Beadeaux, which is what cs 11 checks. The same assumption as the older zone-in steps.
- The Copper Quadav match is the entity name with underscores turned into spaces, compared to `Copper Quadav`. If the live name differs, the slay step waits at `nw_1` and logs `mission waiting on copper quadav` once per gap.
- `_47c` was not read as a second path. Even days on `_47b` are the path.
- Which stored Burning Circle belongs to which Qu'Bia area was not checked. The loss walk picks the closest, as in stage (d).
- Heavens Tower cs 215 depends on `onZoneIn`. `travel()` while `ReturnCS` is still 0 can play it again. The fact finishes 215 before it will talk cs 216.
- An invisible character cannot trade. That is existing behaviour, and it applies to the Delkfutt door.
- The Porphyrion camp is the region centroid, not the spawn point the loader picks.
- The registration log assumes `PBattlefield` is set before `sendRegister` returns. That is the stage (d) assumption.
- Phase 2 stays unkillable until the script's own tick. A weaponskill during the death animation was not tested. No combat change was added for it.
