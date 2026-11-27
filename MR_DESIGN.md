# Mission rank: key bots reach nation rank 6 in game (design)

Design only. No C++. Key bots (Keystone and JP, level 75) reach **nation rank 6** by doing their own nation's missions. No SQL rank grant and no GM command. Rank 6 is what the Xarcabard vial cutscene checks (`ref/JOB_HG_NOTES.md` lines 46 and 68). Rank lives in `profile.rank[nation]` (`src/map/lua/lua_base_entity.cpp` `setRank` lines 8289–8301). A new character is rank 1.

The runner only acts for an endgame bot (the hourglass helper: key bot, and JP when that cohort is in the same helper). Other bots are unchanged. Every switch below defaults to false and is read with `settingOr`. Nothing writes gil, items, or key items except by the normal client packet the script already handles.

## 1. Who must do what

`scripts/globals/missions.lua` `missionType` (lines 788–794) is the gate-guard menu, one row per nation, index = mission id + 1:

| Value | Meaning in `getMissionMask` (lines 822–860) |
| --- | --- |
| 0 | Required once. Blocks the next required mission. |
| 1 | On the menu, does not block the next required mission. |
| 2 | Not on the menu (first-mission cutscene, 2-3's inner legs, Magicite). |
| 3 | Required once, then repeatable. |

`getRequiredRank` (lines 796–811): ids 0–2 need rank 1, ids 3–9 need rank 2, ids 10–12 need rank 3, id 13 needs rank 4, ids 14–15 need rank 5. The menu offers a mission at that rank only when `getMissionRankPoints` passes (lines 774–783, 830–834). A higher rank skips the point check.

`pairs` walks that table (`missions.lua` line 822) and `break`s at the first mission the rank or the previous required mission does not allow. That only yields the retail menu if the array part is visited in index order. That order is what the rank comment on line 790 is written for. Treat index order as true on this server's Lua; if a later build walks `pairs` differently, the menu bits change and the accept option still has to match the script.

A type-2 or type-1 mission can still be required, because the first-time section's `onTrigger` is the only trigger the interaction lookup runs (`scripts/globals/interaction/interaction_lookup.lua` lines 412–417: `onTrigger` does not fall through to the NPC file). Until 1-1 is completed, the gate guard plays the 1-1 offer and never opens the list.

Skippable, not on the rank path (type 1, and not the mission that sets the next rank): Sandy 2-2 Davoi Report, Sandy 3-2 Crystal Spring, Bastok 2-2 Wading Beasts, Bastok 3-2 To the Forsaken Mines, Windurst 2-2 A Testing Time, Windurst 3-2 Written in the Stars. The runner does not take them. Doing them would add rank points; crystals cover that bar instead.

Rank is set by the mission reward, then points are cleared, only when `npcUtil.completeMission` is given `rank` (`scripts/globals/npc_util.lua` lines 803–811). Sandy 1-3 calls `setRank(2)` itself and its reward `rank` is commented out (`scripts/missions/sandoria/1_3_Save_the_Children.lua` lines 19–27 and 36–46), so the points from 1-1 (150) and 1-2 (200) survive the promotion. Bastok 1-3 and Windurst 1-3 put `rank = 2` in the reward, so those points are wiped.

### Rank points (crystals)

Rank 1 cannot donate (`scripts/globals/conquest.lua` lines 1272–1273). From rank 2, a gate guard of your nation (`overseerOnTrade`, lines 1257–1296) takes crystals. The worth table is lines 729–747. Item ids are `scripts/enum/item.lua` lines 2627–2634.

Points per crystal = `floor(4000 / (rank * 12 - worth))` (line 1280). Worth 12 for fire–water (4096–4101). Worth 16 for light and dark (4102–4103). The bar caps at 4000 (lines 1275–1287, and `addRankPoints` in `lua_base_entity.cpp` lines 8328–8340).

| Rank | Elemental | Light or dark |
| --- | --- | --- |
| 2 | 333 | 500 |
| 3 | 166 | 200 |
| 4 | 111 | 125 |
| 5 | 83 | 90 |

`crystalRequirements` (`missions.lua` lines 754–772) is a crystal *count* the point formula converts, not a stack you must trade. `pointsNeeded = 1024 * (crystals - 0.25) / (3 * rankPointMath(rank))` with `rankPointMath = 0.372*rank^2 - 1.62*rank + 6.2` (lines 748–776). Ids missing from the table (0–2, 6–9, 14) need no points.

| Mission id | Taken at rank | Crystal-count in the table | Points needed | Elemental crystals | Light/dark crystals |
| --- | --- | --- | --- | --- | --- |
| 3 (2-1) | 2 | 9 | 672 | 3 | 2 |
| 4 (2-2, skip) | 2 | 17 | 1286 | 4 | 3 |
| 5 (2-3) | 2 | 42 | 3204 | 10 | 7 |
| 10 (3-1) | 3 | 12 | 856 | 6 | 5 |
| 11 (3-2, skip) | 3 | 30 | 2167 | 14 | 11 |
| 12 (3-3) | 3 | 48 | 3477 | 21 | 18 |
| 13 (Magicite) | 4 | 36 | 2152 | 20 | 18 |
| 14 (5-1) | 5 | 0 | always | 0 | 0 |
| 15 (5-2) | 5 | 44 | 2018 | 25 | 23 |

Trade the cheapest kind the bot can farm. Light and dark cost fewer crystals and are worth more. Crystals are not on any shop list (`ref/JOB_SH_NOTES.md`). Signet is already forced on (`bot_ai.cpp` lines 6555–6558), which is what makes crystals drop. The existing farm index maps an item id to loaded mobs that drop it (`bot_ai.cpp` lines 3100–3116). The runner sets `farmItem` / `farmGoal` to a crystal id until `profile.rankpoints` reaches the threshold, then trades that stack to the home gate guard.

### Gate guards (the menu)

The list packet is `startEvent(csid, missionMask, 0, 0, 0, 0, repeatMask)`. The client returns the option in the table below. Every matching mission's `onEventFinish` for that csid runs during handler collection (`interaction_lookup.lua` `runHandlersInData`, lines 278–301); each accept function checks its own option. Sending that option is enough. One bot uses one guard, the nearest of its nation.

| Nation | Guard | Zone | List csid | First-time 1-1 csid | 1-1 option |
| --- | --- | --- | --- | --- | --- |
| Sandy | Ambrotien | 230 | 2009 (`Ambrotien.lua` 27) | 2000 (`1_1` line 59) | 0 |
| Sandy | Endracion | 230 | 1009 (`Endracion.lua` 27) | 1000 (`1_1` line 60) | 0 |
| Sandy | Grilau | 231 | 1009 (`Grilau.lua` 27) | 1000 (`1_1` line 71) | 0 |
| Bastok | Cleades, Rashid, Malduc, Argus | 235, 234, 237, 236 | 1001 (each NPC file line 20) | 1000 (`1_1` lines 40–70) | 0 |
| Windurst | Janshura-Rashura | 240 | 78 (NPC file line 26) | 83 (`1_1` line 88) | 1 |
| Windurst | Zokima-Rokima | 239 | 93 (NPC file line 26) | 96 (`1_1` line 98) | 1 |
| Windurst | Mokyokyo | 238 | 111 (NPC file line 26) | 118 (`1_1` line 108) | 1 |
| Windurst | Rakoh Buuma | 241 | 114 (NPC file line 26) | 121 (`1_1` line 118) | 1 |

Accept options after 1-1 are the mission id, except Sandy's early repeats, which are 100 + id: Bat Hunt 101, Save the Children 102, Davoi Report 104, Infiltrate Davoi 110, Crystal Spring 111. Rescue Drill is 3, Journey Abroad is 5, Appointment is 12, 5-1 is 14, 5-2 is 15 (`handleAcceptMission` at the top of each of those files). Bastok and Windurst use the mission id (1, 2, 3, 4, 5, 10, 12, 14, 15).

Flavor lines (`mission:event` / `messageText` that do not set status, give an item, or complete) are not steps. The runner ignores them.

Positions below are the `!pos` comments in each mission file. Zone numbers are those comments, plus `sql/zone_settings.sql` where the comment has no zone (Horlais 139 line 175, Waughroon 144 line 180, Balgas 146 line 182, Qu'Bia 206 line 242, Fei'Yin 204 line 240, Throne Room 165 line 201, Dangruf 191 line 227).

## 2. San d'Oria (log 0)

Guard for every "accept" and "turn in" row: Ambrotien, unless a step names someone else. Reward rank points are the `mission.reward` block unless noted.

| Mission | Start | Steps | Needs | Gives / rank |
| --- | --- | --- | --- | --- |
| 1-1 Smash the Orcish Scouts, id 0 | Talk, cs 2000, option 0 (`1_1` lines 34–37, 59) | Farm Orcish Axe 16656. Trade 1 to Ambrotien. Finish cs 2020 (`1_1` lines 25, 119–121) | Axe drop | 150 rank points. Rank stays 1 |
| 1-2 Bat Hunt, id 1 | List 2009, option 101 (`1_2` line 24) | Tombstone_Upper in King Ranperre's Tomb (190), cs 4, sets status 2 (`1_2` lines 95–107). Farm Orcish Mail Scales 1112. Trade 1. Finish the trade cs (`1_2` lines 34–36). The repeat trade is a Bat Fang 891 (`1_2` lines 39–41); the first clear is the scales | Scales drop | 200 rank points. Required before 1-3 (type 3) |
| 1-3 Save the Children, id 2 | List 2009, option 102, status 1 (`1_3` lines 30–32) | Arnau in Northern San d'Oria, cs 693, status 2 (`1_3` lines 94–117). Hut_Door in Ghelsba (140, pos in the header). Win `SAVE_THE_CHILDREN`. Win gives Orcish Hut Key and status 3 (`1_3` lines 152–155). Hut_Door cs 55, status 4, key deleted (`1_3` lines 174–185). Ambrotien finish cs (`1_3` lines 36–46) | Party of up to 6. See fights | Rank 2, 1000 gil. Points from 1-1 and 1-2 are kept |
| 2-1 The Rescue Drill, id 3 | List, option 3 (`2_1` line 33). Needs the rank-2 bar | La Theine (102), in order: Galaihaurat cs 110 → status 2; Equesobillot cs 101 → 3; Deaufrain cs 102 → 4; Vicorpasse cs 108 → 5; Laurisse cs 106 → 6; Narvecaint cs 107 → 7 (`2_1` lines 213–337). Ruillont in Ordelle's (193) cs 1 → status 8 and `Option` 1, 2, or 3 (`2_1` lines 402–404). The matching instructor gives a Bronze Sword 16535: Galaihaurat cs 114 if 1, Equesobillot cs 112 if 2, Deaufrain cs 113 if 3 (`2_1` lines 346–360). Trade the sword to Ruillont, cs 2, status 10 (`2_1` lines 375–409). Vicorpasse cs 115 gives Rescue Training Certificate, status 11 (`2_1` lines 364–366). Turn the certificate in at the guard; it is deleted (`2_1` lines 100–101) | One free inventory slot for the sword. Read `Mission[0][3]Option` to know which instructor | 300 rank points |
| 2-3 Journey Abroad, id 5 | List, option 5 (`2_3_0` line 28). Needs the rank-2 bar (3204 points) | See the 2-3 section. This nation visits Bastok and Windurst | Pickaxes or 2 Parana Shields, then a BCNM | Rank 3, 3000 gil, Adventurer's Certificate (`2_3_0` lines 19–25) |
| 3-1 Infiltrate Davoi, id 10 | List, option 110 (`3_1` line 29). Needs the rank-3 bar | Three Davoi (149) `!` spots, one each for East, South, and North Block Code; each increments status (`3_1` lines 248–282). Zantaviat takes the three codes (`3_1` lines 289–312) and the report is given (`3_1` lines 169–170). Chateau door `_6h0` and the guard finish it (`3_1` lines 115–137) | Nothing bought | 300 rank points, plus 100 more at the finish (`3_1` line 137). Type 3, so it blocks 3-3 |
| 3-3 Appointment to Jeuno, id 12 | List, option 12 (`3_3` line 28). Needs the rank-3 bar (3477 points) | Halver cs 508 and Great Hall door `_6h4` cs 537. Status 3 and Letter to the Ambassador (`3_3` lines 140–146). Nelcabrit (Ru'Lude, 243) cs 42, status 4, letter deleted (`3_3` lines 159–185). Lower Delkfutt (184) door `_541`: trade Delkfutt Key item 549, or talk if the key item is already held. Status 5 and the key item (`3_3` lines 194–223). Nelcabrit cs 140, or embassy door `_6r5` cs 39, completes (`3_3` lines 163, 179–180) | Delkfutt Key 549, a drop. Farm it | Rank 4 |
| 4-1 Magicite, id 13 | Not a guard. Rank 4 and the rank-4 bar. Embassy door `_6r5` cs 130. Any option except cancel starts it (`4_1` lines 34–80). Nelcabrit cs 45 does not start it (test in `scripts/tests/missions/sandoria.lua` lines 108–114) | `_6r9` cs 128, Letter to Aldo, status 2 (`4_1` lines 97–119). Aldo (Lower Jeuno, 245) cs 152, Silver Bell, letter deleted, status 3 (`4_1` lines 133–148). Click Magicite in Monastic Cavern (150), Altar Room (152), and Qulun Dome (148). Each click is a cutscene and a key item, no fight (`4_1` lines 294–391). `_6r9` cs 60 takes the three stones and gives the Airship Pass (20000 gil if the pass is already held), status 4 (`4_1` lines 175–204). Nelcabrit cs 36 completes (`4_1` lines 406–411) | See Magicite doors under fights | Rank 5, 10000 gil, Message to Jeuno (`4_1` lines 23–27) |
| 5-1 The Ruins of Fei'Yin, id 14 | List, option 14. Status 9, and the Message to Jeuno key item is deleted (`5_1` lines 28–32). No rank-point bar | Halver cs 533 gives New Fei'Yin Seal, status 10 (`5_1` lines 132–145). Fei'Yin (204) zone-in sets status 11 (`5_1` lines 156–167). Qu'Bia (206) win gives Burnt Seal, status 12, seal deleted (`5_1` lines 172–182). Halver cs 534 completes (`5_1` lines 135–150) | The seal, then the BCNM | 400 rank points on the reward block |
| 5-2 The Shadow Lord, id 15 | List, option 15 (`5_2` line 25). Needs the rank-5 bar (2018 points) | Halver cs 546 and Prince Royal's door `_6h0` cs 547 set status 1 then 2 (`5_2` lines 71–101). Throne Room (165) zone-in and `_4l1` cs 6 set status 3 (`5_2` lines 113–154). Win the battlefield. Shadow Fragment, status 4 (`5_2` lines 138–160). Halver cs 548 completes and deletes the fragment (`5_2` lines 78–106). The same finish adds Zilart mission 0 (`5_2` line 145). Leave that mission alone | BCNM | Rank 6 |

## 3. Bastok (log 1)

Same four guards. List csid 1001. First clear of 1-1 is cs 1000, option 0, not the list (`1_1` lines 23–25, 40–70).

| Mission | Start | Steps | Needs | Gives / rank |
| --- | --- | --- | --- | --- |
| 1-1 The Zeruhn Report, id 0 | Guard cs 1000, option 0 | Zeruhn Mines (172): Rasmus cs 120 gives the Zeruhn Report (`1_1` lines 135–147). Naji in Metalworks cs 710. Completes and deletes the report (`1_1` lines 98–111). Makarim only talks if you already hold it | Nothing | Rank points on the reward block. Rank stays 1. The first-time trigger blocks the list until this is done |
| 1-2 A Geological Survey, id 1 | List, option 1 (`1_2` line 21) | Cid cs 503 gives the Blue Acidity Tester (`1_2` lines 112–130). Three spots in Dangruf Wadi (191) each swap it for the Red Acidity Tester while the blue one is held (`1_2` lines 83–104). One spot is enough. Cid cs 504 completes and deletes the red tester (`1_2` lines 115–135) | Nothing bought | Rank points. Type 0, so it blocks 1-3 |
| 1-3 Fetichism, id 2 | List, option 2 (`1_3` line 30) | Farm one each of Quadav Fetich Head, Torso, Arms, Legs (606–609). Trade all four to a guard. First-time cs 1008 (`1_3` lines 36–47) | Four drops | Rank 2 and 1000 gil (`1_3` lines 22–26). Points wiped |
| 2-1 The Crystal Line, id 3 | List, option 3 (`2_1` line 28). Needs the rank-2 bar | Cid cs 505, option 0. He gives one random crystal 4096–4103 and sets status 1. A full inventory skips the status (`2_1` lines 138–145). Farm a Faded Crystal 613. Trade it to Cid, cs 506, option 0, which gives the C. L. Report (`2_1` lines 103–152). Naji cs 711 or Ayame cs 712 turns the report in (`2_1` lines 92–131, 156–157) | One free slot, then item 613 | 200 rank points |
| 2-3 The Emissary, id 5 | List, option 5 (`2_3_0` line 32). Needs the rank-2 bar | Naji cs 713 gives Letter to the Consuls, status 1 (`2_3_0` lines 113–124). See the 2-3 section. This nation visits Sandy and Windurst | An Aspir Knife or the Sandy errand, then a BCNM | Rank 3 (`2_3_0` line 27) |
| 3-1 The Four Musketeers, id 10 | List, option 10. Needs the rank-3 bar | The mission file's progress events are talks in Bastok and a trip that ends at a guard. No battlefield (`3_1` has no `battlefieldWin`). Follow status from 0 upward; skip `mission:event` lines that do not set status | Nothing bought | 350 rank points. Type 0, so it blocks 3-3 |
| 3-3 Jeuno, id 12 | List, option 12. Needs the rank-3 bar | Same shape as Sandy 3-3: a letter, Nelcabrit, the Delkfutt door `_541` and item 549, then the finish cutscene. Rank is in the reward | Delkfutt Key 549 | Rank 4 (`3_3` line 22) |
| 4-1 Magicite, id 13 | Embassy door, same rule as Sandy. Bastok's door cs is 129 (`4_1` line 47). Cancel does not start it | Same three stones, same Aldo and `_6r9` path as Sandy (`4_1` lines 129–197 and 296–388). Finish is Nelcabrit | Same doors | Rank 5, 10000 gil, Message to Jeuno (`4_1` lines 25–27) |
| 5-1 Darkness Rising, id 14 | List, option 14. No rank-point bar | Same seal, Fei'Yin, and Qu'Bia win as Sandy 5-1. The win check is `RANK_5_MISSION` (`5_1` line 199) | The seal, then the BCNM | 600 rank points |
| 5-2 Xarcabard, the Land of Truths, id 15 | List, option 15. Needs the rank-5 bar | Same Throne Room path as Sandy. Win check is `SHADOW_LORD_BATTLE` (`5_2` line 156) | BCNM | Rank 6 (`5_2` line 24) |

Bastok 3-1's individual NPC lines were not walked one by one beyond "no battlefield, status-driven talks." The generator in section 6 emits those talks from the file. Do not hand-code them from this paragraph.

## 4. Windurst (log 2)

| Mission | Start | Steps | Needs | Gives / rank |
| --- | --- | --- | --- | --- |
| 1-1 The Horutoto Ruins Experiment, id 0 | The guard's first-time cs, option 1, status 1 (`1_1` lines 41–48). Walls uses Zokima-Rokima cs 96 | Hakkuru-Rinkuru in Port Windurst cs 90, status 2 (`1_1` lines 175–180). Inner Horutoto (192) gate `_5c5` cs 42, status 3, and `RandomGizmo` is 1–6 (`1_1` lines 206–212). Click gizmos `_5cp` through `_5cu` until the one whose index matches `RandomGizmo`. That cs gives the Cracked Mana Orb and status 4 (`1_1` lines 52–69, 224–292). The other five play a fail cs and set a bit. Hakkuru-Rinkuru cs 94 completes and deletes the orb (`1_1` lines 311–318). Sama Gohjima and the club/heart NPCs are flavor | Read `Mission[2][0]RandomGizmo` | 250 rank points. Rank stays 1 |
| 1-2 The Heart of the Matter, id 1 | List, option 1, status 1 (`1_2` lines 48–51) | Apururu (Windurst Woods) cs 137 gives the dark mana orbs, status 2 (`1_2` lines 206–219). Pore-Ohre (East Sarutabaruta, 116) cs 46 gives the Southeastern Star Charm, status 3 (`1_2` lines 239–245). Outer Horutoto (194) receptacles `_5ee`–`_5ej` take one orb each (`1_2` lines 64–101). Gate `_5e9` consumes the charm, status 4 (`1_2` lines 344–357). Take the glowing orbs back, status 5 (`1_2` lines 101–106). East Sarutabaruta zone-in consumes them, status 6 (`1_2` lines 376–387). Apururu completes (`1_2` lines 393–404) | Nothing bought | 250 rank points. Type 0, so it blocks 1-3 |
| 1-3 The Price of Peace, id 2 | List, option 2, status 1 (`1_3` lines 27–30) | Leepe-Hoppe (Windurst Waters) cs 140 gives Food Offering and Drink Offering, status 2 (`1_3` lines 149–159). Giddeus (145): Laa Mozi cs 45 takes the food, Ghoo Pakya cs 49 takes the drink, status 3 (`1_3` lines 37–48, 180–181). Back in Waters, the trigger area cs 146 sets status 4 (`1_3` lines 207–217). Any guard's progress cs completes (`1_3` lines 231–273) | Nothing bought | Rank 2 (`1_3` line 23). Points wiped |
| 2-1 Lost for Words, id 3 | List, option 3, status 1 (`2_1` lines 28–31). Needs the rank-2 bar | Tosuka-Porika (Waters) cs 160, status 2 (`2_1` lines 177–182). Nanaa Mihgo (Woods) cs 165 gives the Lapis Monocle, status 3 (`2_1` lines 196–208). Fossil Rocks in Maze of Shakhrami (198) until the Lapis Coral is held (`2_1` lines 241–243). Nanaa cs 169 takes both key items and gives the Hideout Key, status 5 (`2_1` lines 258–267). Inner Horutoto door `_5ca` cs 46, status 6, key deleted (`2_1` lines 288–294). Windurst Walls door `_6n2` (House of the Hero) cs 337, status 7 (`2_1` lines 315–327). Tosuka-Porika cs 168 completes (`2_1` lines 341–346) | Nothing bought | 300 rank points |
| 2-3 The Three Kingdoms, id 5 | List, option 5 (`2_3_0` line 29). Needs the rank-2 bar | Same shape as Sandy 2-3: a home briefing, then one foreign nation's errand, then the other nation's BCNM. Windurst's errand files are `2_3_1` (Sandy) and `2_3_2` (Bastok); the BCNM files are `2_3_3` (Horlais) and `2_3_4` (Waughroon) | See 2-3 | Rank 3 (`2_3_0` line 22) |
| 3-1 To Each His Own Right, id 10 | List, option 10 (`3_1` line 24). Needs the rank-3 bar | Status-driven talks, no battlefield. Same rule as Bastok 3-1: the generator emits the progress steps | Nothing bought | 450 rank points. Type 0, so it blocks 3-3 |
| 3-3 A New Journey, id 12 | List, option 12 (`3_3` line 27). Needs the rank-3 bar | Letter, Jeuno, Delkfutt door `_541` and item 549, then the finish. Same items as Sandy 3-3 | Delkfutt Key 549 | Rank 4 (`3_3` line 23) |
| 4-1 Magicite, id 13 | Embassy door. Windurst also checks `getMissionRankPoints` before the door cs (`4_1` lines 45–63). Door cs 131 | Same three stones (`4_1` lines 161–298). Finish takes the stones and completes | Same doors | Rank 5 (`4_1` line 25) |
| 5-1 The Final Seal, id 14 | The 5-1 accept is option 0 on cs 166 and 190, not the usual list option (`5_1` lines 20–21, 100–101). Confirm which NPC starts 166 and 190 from that file before coding the talk. No rank-point bar | Same seal, Fei'Yin, Qu'Bia. Win check `RANK_5_MISSION` (`5_1` line 159) | The seal, then the BCNM | 600 rank points |
| 5-2 The Shadow Awaits, id 15 | List, option 15 (`5_2` line 24). Needs the rank-5 bar | Same Throne Room path. Win check `SHADOW_LORD_BATTLE` (`5_2` line 166) | BCNM | Rank 6 (`5_2` line 20) |

Windurst 5-1's accept csids (166 and 190) are not the gate-guard list. The file's section header names the NPC. Read that header when generating the step; it was not one of the four list guards.

## 5. 2-3, both foreign nations

One character does both other nations. The first is an errand. The second is that nation's rank-2 BCNM. The shell mission is id 5. Each leg `delMission`s the shell and `addMission`s the leg, then the leg's finish puts the shell back. Sandy's comments call this out (`2_3_0` lines 196–206 and 268–280).

Sandy, Bastok first then Windurst's BCNM (the other order swaps the legs):

| Step | Where | What | Status after |
| --- | --- | --- | --- |
| 1 | Halver, Chateau, cs 505 | Letter to the Consuls. Option is not read (`2_3_0` lines 129–131) | 2 |
| 2 | Savae E Paleade, Metalworks, cs 204 | Switches to `JOURNEY_TO_BASTOK` (id 6). Letter deleted (`2_3_0` lines 210–214) | 3 |
| 3 | Pius, Metalworks, cs 355 | (`2_3_1` lines 47, 77) | 4 |
| 4 | Grohm, Metalworks, cs 423, or 425 if the bag was full | 3 Pickaxes 605 (`2_3_1` lines 77–90) | 5 |
| 5 | A mining point that yields 1x Mythril Sand 599 | The mission script only checks `hasItem`. It does not name a point | 5 |
| 6 | Trade the sand to Savae, cs 205 | Leg completes, shell returns (`2_3_1` lines 59–72) | 6 |
| 7 | Mourices, Windurst Woods, cs 462 | Switches to `JOURNEY_TO_WINDURST2` (id 9) (`2_3_0` lines 272–297) | 7 |
| 8 | Kupipi, Heavens Tower, cs that gives the Dark Key | (`2_3_4` lines 60–61) | 8 |
| 9 | Balgas Dais | Win. Kindred Crest, Dark Key deleted (`2_3_4` lines 28–32) | 9 |
| 10 | Mourices | Leg completes, Kindred Report (`2_3_4` lines 88–92) | 11 |
| 11 | Halver cs 507 | Shell completes, report deleted (`2_3_0` lines 142–145) | Rank 3 |

Sandy, Windurst first: Mourices cs 448 at status 2 starts `JOURNEY_TO_WINDURST` (`2_3_0` lines 269–291). Kupipi gives a Shield Offering (`2_3_2` lines 90–91). Uu Zhoumo in Giddeus takes it (`2_3_2` lines 29–40). Mourices wants 2 Parana Shields 12298 (`2_3_2` lines 137–140). That finish sets status 7, and Savae cs 206 then starts `JOURNEY_TO_BASTOK2` (`2_3_0` lines 200–220), whose win is Waughroon (`2_3_3` line 122).

Bastok's shell: Naji gives the letter, then Helaku (Northern San d'Oria) or Melek (Port Windurst) starts a leg. The Sandy leg includes Warchief Vatgit in Ghelsba and Halver (`2_3_1`). The Windurst leg trades an Aspir Knife 16509 to Uu Zhoumo and uses a Sword Offering / Dull Sword (`2_3_2` lines 29–35, 113–172). The second legs are Horlais (`2_3_3` line 65, `RANK_2_MISSION_1`) and Balgas (`2_3_4` line 30, `RANK_2_MISSION`, Dark Key).

Windurst's shell is the same two destinations: Sandy's BCNM is Horlais (`2_3_3` line 64), Bastok's is Waughroon (`2_3_4` line 98).

Parana Shield 12298 is not in the generated shop catalog (`bot_shops_data.h` has no 12298). Mythril sand 599 is not in `bot_helm_data.h`. Both are gaps. The Bastok-first Sandy path needs a mining yield the current HELM table does not list. The Windurst-first path needs two shields the shop table does not sell. Pick one path per nation in the step table and keep the other in the data so it can be switched without a new generator run.

## 6. Fights

No mission BCNM in this range sets a level cap below `MAX_LEVEL`. `allowTrusts` is true and `maxPlayers` is 6. A level-75 party of six, or one level-75 character, clears each of these. The cap is not the danger. The entry rule is.

The registrant talks to the entry NPC. The menu is event 32000 (`battlefield.lua` `openEntryMenu`, lines 724–729). The client then sends `0x05C` with the arena in the low nibble and the menu index in bits 4–8 (`battlefield.lua` lines 824–828 and 829–843). These mission battlefields use index 0. Arena 1 is the first arena. `registerBattlefield` on success also copies the battlefield effect onto alliance members in the zone who do not already have it (`battlefield.lua` lines 906–917). Those members still have to talk to the entrance to walk in.

`BattlefieldMission:checkRequirements` (`battlefield.lua` lines 1425–1439): the registrant needs the mission and the status **equal** to `requiredMissionStatus`. A non-registrant may have completed that mission, or have status **greater or equal**. Rank-2 scripts replace this with their own `entryRequirement`.

| Fight | Zone, entry | Mobs | Limit | Who may enter | Level 75 |
| --- | --- | --- | --- | --- | --- |
| Save the Children. Id `SAVE_THE_CHILDREN` (32) | Ghelsba 140, Hut_Door. `save_the_children.lua` lines 8–24 | Fodderchief Vokdek and two adds. All must die (lines 29–39) | 10 min | Sandy mission 2, status exactly 2 for the registrant. Helpers need that Sandy mission completed, or status ≥ 2. A Bastok or Windurst character does not have Sandy mission 2, so they cannot enter | Easy. One party, solo allowed by the script |
| Rank 2, Horlais. `RANK_2_MISSION_1` | Horlais 139, `BC_Entrance`. `Horlais_Peak/rank_2_mission.lua` lines 6–27 | Dread Dragon, Spotter (line 40) | 15 min | Registrant: Windurst `THE_THREE_KINGDOMS_SANDORIA2` or Bastok `THE_EMISSARY_SANDORIA2`, status ≥ 9. Helper: that, or their own mission id 5 completed | Easy |
| Rank 2, Waughroon. `RANK_2_MISSION_2` | Waughroon 144, `BC_Entrance`. `Waughroon_Shrine/rank_2_mission.lua` lines 8–28 | Dark Dragon, Seeker (line 41) | 15 min | Registrant: Sandy `JOURNEY_TO_BASTOK2` or Windurst `THE_THREE_KINGDOMS_BASTOK2`, status ≥ 10. Helper: that, or their own mission id 5 completed | Easy |
| Rank 2, Balgas. `RANK_2_MISSION` | Balgas 146, `BC_Entrance`. `Balgas_Dais/rank_2_mission.lua` lines 8–27 | Black Dragon, Searcher (line 40) | 15 min | Registrant: Sandy `JOURNEY_TO_WINDURST2` or Bastok `THE_EMISSARY_WINDURST2`, and the Dark Key. Helper: that, or their own mission id 5 completed | Easy |
| Rank 5, Qu'Bia. `RANK_5_MISSION` | Qu'Bia 206, `BC_Entrance`. `rank_5_mission.lua` lines 11–31 | Archlich Taber'quoan plus sorcerers and warriors. Archlich death wins (lines 33–57) | 15 min | `NEW_FEIYIN_SEAL`, or mission id 14 already completed, on the character's own nation | Easy for six level-75s. The adds are the only mechanic |
| Shadow Lord. `SHADOW_LORD_BATTLE` | Throne Room 165, `_4l1`. `shadow_lord_battle.lua` lines 9–25 | Two phases. Phase-1 death plays cs 32004 and spawns phase 2 (lines 27–45, 47–80). Phase 2 dies to win. 30 min | Registrant: own-nation mission 15, status exactly 3. Helper: that mission completed, or status ≥ 3 | Easy. Do not send a weaponskill into the second phase's scripted explode; killing him is enough |

Magicite has no fight on this server. Clicking the Magicite NPC plays the cutscene and gives the stone (`4_1` `onEventFinish` for events 44 and 0). The three retail NMs are not spawned by these scripts.

Doors that are not fights, and that a walking bot still has to pass:

- Qulun Dome door `_440` stays locked without the Silver Bell (from Aldo) **and** the Coruscant Rosary **and** the Black Matinee Necklace (`scripts/zones/Qulun_Dome/npcs/_440.lua` lines 12–19). Those two extra key items are granted by the Jeuno quests Mysteries of Beadeaux I and II (`scripts/quests/jeuno/Mysteries_of_Beadeaux_I.lua` line 55, `Mysteries_of_Beadeaux_II.lua` line 30), which are not part of Magicite. The mission test teleports onto the stone and never opens the door (`scripts/tests/missions/sandoria.lua` lines 166–168). Whether a path reaches the stone without `_440` was not checked.
- Castle Oztroja's torch doors open with the Yagudo Torch (`scripts/zones/Castle_Oztroja/npcs/_47y.lua` line 27). Muckvix gives that torch during Magicite after Paya-Sabya's cs 80 (`4_1` lines 247–248 and 268–281). The stone cutscene does not check the torch. The doors do.
- Lower Delkfutt `_541` is a trade, not a fight (`3_3` lines 194–223).

`travel()` must not be used to appear inside Horlais, Waughroon, Balgas, Qu'Bia, or the Throne Room. That packet sets `requestedZoneChange` (`bot_ai.cpp` lines 6108–6113) and skips the burning circle. Ghelsba, Fei'Yin, Davoi, and the Horutoto ruins are normal zones; `travel()` to the NPC coordinate is the same zone change shops already use.

## 7. What bots can already do

| Step | Today | Gap |
| --- | --- | --- |
| Read mission, status, rank, rank points, key items | Yes. `m_missionLog[nation].current`, `statusUpper`/`statusLower`, `complete[64]` (`src/common/mmo.h` lines 284–288). Status is `(statusUpper << 16) \| statusLower` (`lua_base_entity.cpp` lines 8788–8801). Rank is `profile.rank[nation]`, points are `profile.rankpoints`. Key items are `PChar->keys.tables` (`charutils.cpp` `hasKeyItem`, lines 4018–4029). CoP is already read this way (`bot_ai.cpp` line 4900). Reads only. The runner never calls `addMission` or `setRank` | None |
| Talk to a named NPC | `sendTalk` is client 0x01A Talk (`bot_shop.cpp` lines 250–257). The server accepts it within 6 yalms (`ref/JOB_SH_NOTES.md`). `findNpc` exists (`bot_shop.cpp` line 277) | The mission runner has to choose the NPC and walk there. Nothing talks to a gate guard today |
| Finish a cutscene with a chosen option | `finishEvent` always sends `0x05B` `EndPara` 0 (`bot_ai.cpp` lines 271–288). `think` does that for every open event that is not a battlefield menu (`bot_ai.cpp` lines 6567–6585). Hourglass finishes its own events first, with option 0 or with the cancel bit | Option 0 happens to accept Sandy and Bastok 1-1, Cid's crystal (Bastok 2-1 cs 505), and Magicite's door. It does **not** accept Bat Hunt (101), Save the Children (102), Windurst 1-1 (1), or any later list option. The runner must send the right `EndPara` before `finishEvent`, and must not let `finishEvent` answer a mission csid it owns. Unknown mission cutscenes get the cancel option `1 << 30` (`utils.lua` line 8, the hourglass pattern) so a bad option cannot accept the wrong mission |
| Trade one item | Gather already sends `0x036` with one inventory slot (`bot_ai.cpp` lines 2554–2567). Hourglass sends gil the same way | The packet has 10 slots. Fetichism needs four items in one trade (`1_3` line 37). Crystal donation needs a stack, and `getItemQty` sums the item (`conquest.lua` lines 1268–1280), so one slot with the crystal count is enough. A multi-slot fill of `ItemNumTbl` does not exist yet |
| Farm a drop | `farmIndex` plus `farmItem` / `farmGoal` (`bot_ai.cpp` lines 3100–3116, 3928, 4212) | The runner sets the item id and the goal (1, or 4 for the fetiches, or N crystals). The mob has to be loaded on this process. A drop that only exists in an unloaded zone is invisible to the index |
| Mine mythril sand, buy a Parana Shield | HELM and shops exist | 599 is not in `bot_helm_data.h`. 12298 is not in `bot_shops_data.h`. 2-3 cannot finish until one of those is added or the other leg is chosen |
| Change zone | `travel()` (`bot_ai.cpp` lines 6073–6118). It does not walk an airship or rent a chocobo. It is the zone change shops and the hourglass already use | Battlefield zones are refused by policy in the runner, not by `travel()`. `refuseEvent` only blocks Sky, Sea, and Dynamis |
| Enter a BCNM as a follower | `answerEntry` and `followIn` (`bot_ai.cpp` lines 722–797). `answerEntry` sends `0x05C` with `(menuIndex << 4) \| leader's arena` (line 747). It returns false unless the **leader is already inside** | A bot party has no one inside to follow. The registrant path (talk to `BC_Entrance` or Hut_Door or `_4l1`, send `0x05C` with arena 1 and index 0, fight, finish the win cs 32001) does not exist. `finishEvent` on event 32000 would send option 0, which `redirectEventUpdate` treats as cancel (`battlefield.lua` lines 799–801) |
| Fight | Existing combat, claim, weaponskills, cures | No new combat. The runner yields the tick while `IsEngaged`. Death and raise stay on the current path (`bot_ai.cpp` lines 6482–6539) |
| Wait out a cutscene | `think` returns while `isInEvent()` (lines 6567–6586) | Same, once the option is the mission's option |
| Party follow | `follow` (`bot_ai.cpp` line 641) and `leaderOf` (line 399) | The mission runner must not run on a member while the leader is walking the step, or the member will try to talk at the same time |

Char vars such as `Mission[0][3]Option` and `Mission[2][0]RandomGizmo` are character variables. Reading them is the same kind of state read as the mission log. Writing them from C++ is not allowed; the script sets them when the cutscene finishes.

## 8. Build, five jobs

Each switch defaults to false. Each is testable on the test server with the earlier switches on. A later switch does nothing while the earlier one is off.

### (a) `MISSIONS` — engine, plus 1-1 through 1-3

Files: `src/bot_mission.cpp`, `src/bot_mission_data.h`, `tools/build_missions.py`. Hooks: `bots.h` (the switch, a trip struct, `onMission`); `bot_ai.cpp` `think`, in the `isInEvent` block, before `finishEvent` (the call at line 6584); one call from the idle path so a trip can walk. `settings/bots.lua.example` only.

The data table for this job is only 1-1, 1-2, and 1-3 for all three nations. Sandy 1-3 includes the one Ghelsba entry, because rank 2 does not happen without that win. That entry is the registrant packet from section 6, not `followIn`.

Settings: `MISSIONS = false`.

Logs, one line each, with the character name:

- `bots: <name> mission accepted sandoria 0` when `mission:begin` has run for Smash the Orcish Scouts.
- `bots: <name> mission complete sandoria 0` when that mission's `complete` has run and the current mission is back to none.

The same two lines with `bastok` or `windurst` are the other nations' 1-1. `MR_TEST.json` watches the Sandy pair. The bot is a San d'Orian key bot, rank 1, 1-1 not completed. Bastok 1-1 and Windurst 1-1 are the same test with the nation word changed; those two do not use option 0.

Risks: `finishEvent` still answers the cutscene if the runner returns false. The runner must claim the csid. The Orcish Axe farm waits on a loaded Orc. Ghelsba is the first battlefield a bot registers; if `0x05C` Mode 1 is wrong, this is where it shows. Sandy 1-3's win option in the test is 2 (`sandoria.lua` line 85). Confirm that option against `onEventFinishWin` before sending 0.

### (b) `MISSION_RANK` — crystal trades

Same file. No new hook. After a rank-up the runner farms crystals until `profile.rankpoints` meets the next row in the points table, then trades them to the home guard. Rank 1 does not trade.

Settings: `MISSION_RANK = false`. Needs `MISSIONS`.

Test: a rank-2 bot with 0 points, after Sandy 1-3. It farms, trades, and the next think sees points ≥ 672, which is 2-1's bar. One log line: `bots: <name> rank points <have>/<need>`.

Risks: the trade packet's quantity has to be the stack, not 1, or the guard only pays for one crystal. A full bar (4000) makes the guard refuse (`conquest.lua` lines 1275–1276). Stop at the threshold.

### (c) `MISSION_ABROAD` — 2-1, 2-3's talks and trades, not the BCNM

The data table grows by 2-1 and the 2-3 legs up to the burning-circle step. At the BCNM step the runner logs `bots: <name> mission waiting on battlefield` and does not enter. 2-1 is fully finishable (talks and one trade).

Settings: `MISSION_ABROAD = false`. Needs `MISSIONS` and `MISSION_RANK`.

Risks: Bastok 2-1 cs 505 only advances on option 0, and only if the random crystal fits. Rescue Drill's sword instructor depends on a char var. Mythril sand and Parana Shields are still missing; the chosen 2-3 leg stops there with `bots: <name> mission stopped: no way to get item <id>` rather than skipping the leg.

### (d) `MISSION_BCNM` — register, fight, win

Generalizes the Ghelsba packet. The registrant is the party leader. Members use the existing `followIn` once the leader is inside. Win cutscene 32001 is finished with the option the content's `onEventFinishWin` actually reads. Then the mission's post-win NPC (Hut_Door cs 55, Kupipi, Halver) runs under the earlier engine.

Settings: `MISSION_BCNM = false`. Needs `MISSIONS`. With `MISSION_ABROAD` also on, 2-3 can finish and rank becomes 3.

Risks: a member whose status is short of the entry rule is left outside, not ported in. Shadow Lord's phase-2 spawn is server-side after cs 32004 (`shadow_lord_battle.lua` lines 27–45); the bots only have to still be in the arena and hit the new mob. Two-phase timing is the main risk.

### (e) `MISSION_TO_RANK6` — 3-1, 3-3, Magicite, 5-1, 5-2

The rest of the table. 3-1 is talks. 3-3 and the Delkfutt key are a farm plus a trade. Magicite is talks and three stone cutscenes, plus the torch if the path needs Oztroja's doors. 5-1 and 5-2 are the two battlefields from (d).

Settings: `MISSION_TO_RANK6 = false`. Needs `MISSIONS`, `MISSION_RANK`, and `MISSION_BCNM`.

Risks: the Qulun door and the two Beadeaux quests. If the stone is behind `_440`, this job stops and logs `bots: <name> mission stopped: Qulun door` instead of starting those quests. 5-2 also adds a Zilart mission; do not start a Zilart runner.

Off: `MISSIONS` false means `onMission` returns immediately and drops a trip. An event that is already open still gets the cancel option, so the bot is not stuck in a cutscene. `MISSION_BCNM` false means a Ghelsba or burning-circle talk is not sent; Sandy 1-3 waits at the door. The other three switches only add steps, so off means those steps are not in the table the runner walks.

## 9. Data

Same pattern as shops: a script reads the server tree and writes a header. Do not edit the header by hand.

```
python -I tools/build_missions.py /home/cocien/src/server-ref
```

The script emits facts it can see without executing Lua:

- From each mission file: `progressEvent` / `progressCutscene` id, the NPC or door name, the zone, `option == N` on the accept function, `tradeMatches` item ids and counts, `giveKeyItem` / `delKeyItem` / `giveItem` ids, `setMissionStatus` values, `battlefieldWin` ids, `rank` and `rankPoints` in the reward.
- From the gate-guard NPC files: the list csid.
- From `item.lua`, the key-item enum, and `zone_settings.sql`: the numbers.
- From each battlefield file named by those win ids: zone, entry NPC, `maxPlayers`, `levelCap`, `timeLimit`, `requiredMissionStatus`, mob names.

It does not emit step order. The Lua is a set of sections guarded by status, not a list. Order lives in a short hand-written chain in `bot_mission.cpp`, one array per mission id, each entry an index into the generated fact table (`Talk`, `Trade`, `Farm`, `Battlefield`, `ZoneIn`, `Crystals`). The chain is the tables in sections 2–5. A fact the chain does not reference is not a step, which drops the flavor dialogue.

Hand-written, not generated: the points table in section 1 (it is a formula, and the script can print it as a comment so a formula change is visible), the choice of which 2-3 leg to run, and the "do not `travel()` into a battlefield zone" rule.

`RandomGizmo` and Rescue Drill's `Option` are read at runtime. They are not in the header.

## 10. Party

Key bots already party by nation in practice: a party forms among key bots, members follow `leaderOf`, and the leader is the party leader (`bot_ai.cpp` `follow` line 641, `leaderOf` line 399). Mission work uses that party. It does not make a new one.

- One nation per party. The leader is the existing party leader. If the leader's nation is not the mission being run, that party is not on a mission.
- The leader walks. Members `follow`. They do not talk and they do not trade.
- Every character has their own mission log. The leader finishing a cutscene does not finish it for anyone else. After the leader's step completes, the next member who is on that same step becomes the one who talks, one at a time, so two bots are not inside 6 yalms of the NPC together. The hourglass errand already waits on a real player within 6 yalms; reuse that wait for a real player, and queue fellow bots instead of aborting.
- A fight is the whole party. Open-world kills (Orcs, bats, Quadav, the Delkfutt giant that drops the key) use the normal claim. The member who needs the drop lots it; the others do not lot that item.
- A BCNM: the leader registers only when every same-nation member is at the status `checkRequirements` wants. Anyone short stays on the earlier step. Members enter with `followIn` after the leader is inside. Other-nation members enter only when that battlefield's helper rule matches their own log (their mission id 5 done, for a rank-2 BCNM; their own 5-1 done or the seal held, for Qu'Bia; their own 5-2 done, for the Shadow Lord). Otherwise they wait outside the entrance. They never take a talk or a trade on a nation that is not theirs.
- A real player in the party pauses the runner, the same way the hourglass errand pauses. The bots follow and fight. They do not walk off to a gate guard.
- JP and Keystone still do not mix. A JP party runs the same table for whatever nation those characters are.

## 11. Open questions

1. 2-3's first leg. Bastok-first needs mythril sand, which the HELM table does not list. Windurst-first needs two Parana Shields, which the shop table does not sell. Which leg should the first build use, and is adding one mining row or one shop row acceptable?
2. Qulun Dome. If `_440` blocks the Aurastone, Magicite cannot finish without Mysteries of Beadeaux I and II. Should those two quests be a later job, or is the stone reachable without the door?
3. Windurst 5-1 is accepted on cs 166 and 190 with option 0, not on the gate-guard list. Worth a look at that file's NPC before (e), in case it is not a guard.
4. Sandy 1-3's test finishes the win cutscene with option 2. The generic finish path sends 0. Which option does `onEventFinishWin` require?
5. Trust ciphers. Several 2-3 and Magicite cutscenes grant a cipher when `ENABLE_TRUST_QUESTS` is 1 (Halver in `2_3_0` lines 133–138, Kupipi in the Windurst legs). The runner should take the mission option and let the cipher land if the bag has room. Confirm the bag should be allowed to fill with ciphers the bots will not summon.
6. The Zilart mission added at the end of 5-2. Leave it at mission 0, or is rank 6 the only goal and a later job will pick Zilart up?

## 12. Assumptions

- `pairs` on `missionType` walks mission ids in order. The menu's `break` depends on it (`missions.lua` line 822).
- `travel()` into a normal zone runs `onZoneIn`, including Fei'Yin status 11 and the Throne Room arrival cutscene. That is the same assumption the hourglass notes record for Xarcabard, and it was not re-tested here.
- A loaded mob's drop list is enough to farm the Orcish Axe, the mail scales, the four fetiches, the Faded Crystal, and the Delkfutt Key. If none of those mobs is loaded on the bot's process, the farm waits. That wait is not a failure.
- Magicite's three stones do not require a kill. That is what the mission scripts do. It is not what retail does.
- Bastok 3-1 and Windurst 3-1 have no battlefield. Their step list is "every progress event that sets status, in status order," and the generator is what prints the NPC names. This design does not list those NPCs one by one.
- The points in section 1 were computed from the two functions cited there. They were not read back out of a running server.
