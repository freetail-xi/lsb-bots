# Job JU: unlock a job the way a player does

`PLAYER_JOBS` defaults to false (`bots.h` `playerJobsOn`, `settings/bots.lua.example`). Off, a job change still unlocks the job at level 1. On, only a key bot (Keystone when `KEY_BOTS`, or JP when `JP_BOTS`) walks that job's real quest. A pool bot is limited to jobs it already has. Nothing here grants a job, an item, or a key item. Quest scripts do that when the bot's packets reach them.

The steps are one table, `bots::ju::kSteps` in `bot_job_data.h`. `jobUnlock` in `bot_mission.cpp` picks the first ready row and hands it to the mission runner (`runFact`: talk, trade, zone-in, NM, battlefield). The trip is marked `job` so a nation mission cannot take it.

## Switch off

`onJobUnlock` is not called (`bot_ai.cpp`, the tick checks `playerJobsOn` first). `ensureLevel` (`bot_gear.cpp`) still sets the unlock bit and level 1. `takeJob` does not look at the bit. There is no `job quest` line.

## Switch on

`ensureLevel` does not set the unlock bit. If the bit is already set and the level is 0, it stores level 1 and saves. That is the quest's own level-1 write, not an unlock.

`takeJob` returns before `ensureLevel` and before the job-change packet when the main job's bit is unset or its level is 0. A key bot who is not a citizen stores that job in `jobWant`. A pool bot returns with no log and no quest. A locked support job is dropped from the change; the main job still changes when it is already unlocked.

The tick calls `onJobUnlock` before `onMission`. A job trip is not a nation mission, so `onMission` leaves it alone. While a step is waiting on a timer (the chocobo's 45 seconds, the samurai's three Vana days), the trip is dropped and missions run. The quest resumes when the timer elapses.

A ready step pauses a nation-mission walk that is not a fight, a farm, or a battlefield, and logs `bots: <name> pauses a mission walk for a job quest`. It does not pull a bot out of a fight.

A real player in the party clears the quest path and keeps the trip. The runner still yields the NPC or the NM to a player standing there.

Items the step trades or must hold go through `seekPlayerItem` (buy, craft, gather, hunt). The bot leaves a bot-only party first, because that shop runs only while the bot is alone. No source logs `bots: <name> job quest stopped: no source for item <id>` and waits an hour. Nothing is granted.

Starting a step logs `bots: <name> job quest <step>`. When the job's bit is set and its level is above 0, the trip ends with `bots: <name> unlocked <job>`. A job with no rows (the six starting jobs, and the seven listed at the end) logs `bots: <name> job <job> has no unlock quest yet` once, then waits an hour. A pool bot never logs either line.

Level 255 in the table means `main.ADVANCED_JOB_LEVEL`. If that setting is 0, the level check is skipped (those jobs are already unlocked at creation).

## Paladin

Prerequisites are in the same table. Balasiel is `17719359` in Chateau d'Oraguille.

1. A Squire's Test. `scripts/quests/sandoria/A_Squires_Test.lua`. CS 616 when `Option` is 0 (line 33), CS 631 when it is 1 (line 35). Trade a revival tree root (940) for CS 617 (line 70).
2. A Squire's Test II, level 10, after the first quest is complete. Accept CS 625. Davoi `qm2` (`17568172`) sets `Quest[0][19]Timer` for 30 seconds. `qm3` (`17568173`) gives the dawndrop key item (141) only while that timer is still running. The pool row waits out the timer so the bot does not refresh it. Turn-in is Balasiel CS 626 with the key item.
3. A Knight's Test, advanced level, after test II. `scripts/quests/sandoria/A_Knights_Test.lua`. Accept CS 627 (line 40) or CS 635 (line 42). Cahaurme CS 633 gives Book of the East (KI 144, line 104). Baunise CS 634 gives Book of the West (KI 145, line 93). The Davoi well (`17388011`) gives the Knight's Soul (KI 146) with no cutscene once both books are held. Balasiel CS 628 completes it. `unlockJob(PLD)` is line 115.

## Dark Knight

Blade of Darkness. `scripts/quests/bastok/Blade_of_Darkness.lua`. Gumbah (`17735684`, Bastok Mines) CS 99 accepts it. Zoning into Zeruhn Mines from Palborough plays CS 130 when `Prog` is 0 (line 52) and CS 131 when the Chaosbringer (16607) is missing (line 54). Both give the sword (lines 62 and 68).

The bot equips it with `GP_CLI_COMMAND_EQUIP_SET` (0x050), the same packet as a player's equip. `scripts/items/chaosbringer.lua` line 22 counts a kill only when the sword is equipped, the quest is accepted, the target's HP is already 0, and the count is under 200. The bot fights normal mobs in South Gustaberg and skips any with a real player within 6 yalms. It does not grant kills.

Zoning into Beadeaux from Pashhow plays CS 121 once `ChaosbringerKills` is at least 100 (line 78). `unlockJob(DRK)` is line 88.

## Beastmaster

1. Chocobo's Wounds, level 20. `scripts/quests/jeuno/Chocobos_Wounds.lua`. Brutus (`17776652`, Upper Jeuno) CS 71 option 1 accepts. The chocobo (`17776650`) takes one clump of gausebit wildgrass (534) at a time. Gysahl greens play a different scene and do not advance it. `Prog` 1 through 6 are CS 57, 58, 99, 59, 60, and 64. Each sets `Quest[3][4]Timer` to now plus 45 seconds (line 156 and the same write after each feed). The row's timer check reads that `Timer` var, not `Prog`.
2. Save My Son, advanced level, after the wounds quest. The Lower Jeuno door (`17780840`) CS 164 accepts. Nightflowers (`17293708`, Qufim) only while Vana'diel time is after 21:30 or up to 05:40, `Prog` 0. The door CS 163 finishes it at `Prog` 1.
3. Path of the Beastmaster. `scripts/quests/jeuno/Path_of_the_Beastmaster.lua`. Brutus CS 70. `unlockJob(BST)` is line 34. Save My Son has to be complete.

## Bard

1. The Old Monument, advanced level. Mertaire (`17780764`, Lower Jeuno) CS 102 while `Prog` is 0. The quest stays available until the parchment trade. Buburimu song runes (`17261137`) CS 0 at `Prog` 1, then a trade of parchment (917) for CS 2 at `Prog` 2.
2. A Minstrel in Despair, after the monument quest. The same runes take another sheet of parchment (917) when the poetic parchment (634) is missing. Mertaire CS 101 takes the poetic parchment and completes it.
3. Path of the Bard. `scripts/quests/jeuno/Path_of_the_Bard.lua`. Valkurm song runes (`17199695`) CS 2. There is no accept. `unlockJob(BRD)` is line 48.

## Ranger

The Fanged One. `scripts/quests/windurst/The_Fanged_One.lua`. Perih (`17764470`, Windurst Woods) CS 351 accepts. Tiger Bones (`17269227`, Sauromugue Champaign) spawn Old Sabertooth (`17268808`) with no cutscene while `Prog` is 0 (`The_Fanged_One.lua` line 127).

The bot follows the cat and stays inside 32 yalms. It never targets it. `scripts/zones/Sauromugue_Champaign/mobs/Old_Sabertooth.lua` line 88 sets `Quest[2][31]Wait` for 300 seconds if the cat takes damage, and then there is no fang. If the cat dies of its own poison, `Quest[2][31]Timer` is set and the bones give the old tiger fang (KI 117) for three minutes. The follow row steps aside while that timer is running so the bones row can click. Perih CS 357 with the fang unlocks ranger. `unlockJob(RNG)` is `The_Fanged_One.lua` line 91.

## Samurai

Forge Your Destiny. `scripts/quests/outlands/Forge_Your_Destiny.lua`. Jaucribaix (`17809424`, Norg) CS 25 option 1 accepts (line 36).

Aeka (`17809427`) CS 44 gives the lump of oriental steel (1151) while Option bit 0 is off (line 132). Ranemaud (`17809421`) CS 40 gives the sacred sprig (1198) while bit 1 is off (line 184). Both wait until `Quest[5][129]waitTime` is 0, so they are not repeated during the three-day wait.

Zi'Tah `qm2` (`17273394`) takes a hatchet (1021) and spawns the Guardian Treant (`17272838`). The same point then takes the sprig and gives the sacred branch (1153). Konschtat `qm3` (`17220158`) takes the oriental steel and spawns the Forger (`17219999`). The Forger's drop list always includes a lump of bomb steel (1152). The bot lots it the same way any other kill is lotted. It is not granted.

If the steel or the sprig is lost before it is used, Aeka CS 47 trades a chunk of darksteel ore (645) (line 119) and Ranemaud CS 43 trades two chunks of gold ore (737) and one chunk of platinum ore (738) (line 174). Those rows do not run once the bomb steel or the branch is already in the bag, and the sprig replacement only runs while `Prog` is still 0.

Jaucribaix CS 27 trades the bomb steel and the sacred branch and sets `waitTime` to now plus 10368 seconds (three Vana days). CS 29 completes it after that. `unlockJob(SAM)` is line 206. During the wait the bot goes back to missions.

## Ninja

Ayame and Kaede. `scripts/quests/bastok/Ayame_and_Kaede.lua`. Kaede (`17743910`, Port Bastok) CS 240 accepts. Kagetora (`17743879`) CS 241 at `Prog` 0. Ensetsu (`17743909`) CS 242 at `Prog` 1.

Korroloka `qm2` (`17486242`) spawns three leeches, ids `17486187` through `17486189` (line 92). One death sets the local `nmDefeated` (`isNMDefeated`, line 35, and `onMobDeath`, line 109). The bot fights a living leech and yields if a real player is on it. When none are left up, the same trigger gives the strangely shaped coral (KI 257) and sets `Prog` 3 (line 88).

Ensetsu CS 245 at `Prog` 3. Ryoma (`17809466`, Norg) CS 95 at `Prog` 4 gives the sealed dagger and takes the coral. Ensetsu CS 246 at `Prog` 5 unlocks ninja. `unlockJob(NIN)` is line 188.

## Dragoon

The Holy Crest is NPC scripts, not one quest file. The char var is `TheHolyCrest_Event`.

1. Arminibit (`17727559`, Port San d'Oria) CS 24 at var 0, advanced level, quest still available. `scripts/zones/Port_San_dOria/npcs/Arminibit.lua` line 21 sets the var to 1.
2. Novalmauge (`17461511`, Bostaunieux Oubliette) CS 6 at var 1. His script line 44 sets the var to 2.
3. Morjean (`17723419`, Northern San d'Oria) CS 65 at var 2 accepts the quest and sets the var to 3 (`Morjean.lua` line 26).
4. Any Maze of Shakhrami excavation point takes a pickaxe (605) and gives the wyvern egg (1159) while the var is 3. The row uses point `17588780` (about 210.8, -0.6, -100.2). The comment position in the script does not match a point in the zone data. Every excavation point runs the same script (`scripts/zones/Maze_of_Shakhrami/npcs/Excavation_Point.lua` line 12).
5. Morjean CS 62 option 0, holding the egg, sets the var to 4 (line 28).
6. Meriphataud `qm1` (`17265243`) CS 56 trades the egg and sets the var to 5 (`qm1.lua` line 27), then starts CS 33. The runner ends CS 33 with option 0.
7. Rahal (`17731592`, Chateau d'Oraguille) CS 60 at var 5, while the dragon curse remedy (KI 294) is missing.
8. Ghelsba Hut Door (`17350951`), battlefield 33, menu index 1, area 1. This is not the mission battlefield on the same door (that one is battlefield 32, menu 0). The circle is not in the mission circle list, so Save the Children is unchanged. `minPlayers` is 0 because the mission registrant check would never pass. The win scene is 32001. `scripts/battlefields/Ghelsba_Outpost/holy_crest.lua` line 34 requires the option to be non-zero, and line 38 is `unlockJob(DRG)`. The option names the wyvern (`option + 1`, line 39). The runner sends option 1. A real player at the door still comes first.

## Summoner

I Can Hear a Rainbow. `scripts/quests/windurst/SMN_I_Can_Hear_a_Rainbow.lua`. The bot must hold a carbuncle ruby (1125) and be at the advanced level. The ruby is sought the player way. The Windurst Walls door `_6n2` (`17756175`) CS 384 accepts.

While `Prog` is 0 and the ruby is held, zone-ins in weather the bot has not recorded yet play that zone's scene. `kRainbows` in `bot_job_data.h` is the zone list. The runner prefers a loaded zone whose current weather is a missing element (none or sunshine, fire, ice, wind, earth, thunder, water). Auroras and gloom do not count. The seventh new light sets `Prog` to 1 inside `onEventUpdate` when the counter is already 6 (`SMN_I_Can_Hear_a_Rainbow.lua` line 93), before the bit is stored. The runner sends event-end mode Update (0x05B mode 1) and only then End (mode 0). Without the update, `Prog` stays 0.

La Theine `qm3` (`17195653`) CS 124 trades the ruby at `Prog` 1. `unlockJob(SMN)` is line 552.

## Left for a later job

These have no rows. A key bot whose plan asks for one logs `has no unlock quest yet` and does not start it.

- Blue Mage. An Empty Vessel, `scripts/quests/ahtUrhgan/An_Empty_Vessel.lua`. Advanced level (line 33). CS 60, then item trades and fights. `unlockJob(BLU)` is line 186.
- Corsair. Luck of the Draw, `scripts/quests/ahtUrhgan/Luck_of_the_Draw.lua`. Advanced level. CS 547 accepts, then 548 and battlefield scenes 2 and 3. `unlockJob(COR)` is line 129. Equipped for All Occasions is after the unlock.
- Puppetmaster. No Strings Attached, `scripts/quests/ahtUrhgan/No_Strings_Attached.lua`. Advanced level. CS 434, 260, 266, 262, 264, 265. `unlockJob(PUP)` is line 140.
- Dancer. Lakeside Minuet, `scripts/quests/jeuno/Lakeside_Minuet.lua`. Advanced level and `ENABLE_WOTG == 1` (line 26). Laila CS 10111 (line 31). Later scenes 10112 through 10121, 888, and 100. `unlockJob(DNC)` is line 110. The Unfinished Waltz is not the unlock.
- Scholar. A Little Knowledge, `scripts/quests/crystalWar/A_Little_Knowledge.lua`. Advanced level. Erlene CS 10, then 8, 11, 14, 6, and 12. `unlockJob(SCH)` is line 166. A later section needs scholar level 5 and is not the unlock.
- Geomancer. Dances with Luopans, `scripts/quests/adoulin/Dances_with_Luopans.lua`. Advanced level. CS 32 and 31, then 36, 35, 33, and 34. `unlockJob(GEO)` is line 211.
- Rune Fencer. Children of the Rune is on Octavien, `scripts/zones/Eastern_Adoulin/npcs/Octavien.lua`, not a file under `scripts/quests/`. Adoulin log, char var `RUN_COTR`. Advanced level. CS 23 starts it (line 78). CS 25 while accepted, CS 26 with a Yahse wildflower petal, CS 29 if the reward is pending. `unlockJob(RUN)` is line 95. Zone 257, about 100.58, -40.15, -63.83.

## Not confirmed here

This tree was not compiled. The header `bot_job_data.h` was syntax-checked on its own. The manager compiles the module. The game client was not launched.

Build fixes: `wearMain` includes `map/items/item_equipment.h` so `getEquip` is a complete `CItemEquipment`. The bag slot is `CItemContainer::SearchItem` (`GetSize` is the last slot, inclusive; there is no `getExSize` or `getItemID`). `plan.extra` is two `uint8` jobs, `extra[0]` and `extra[1]`.
