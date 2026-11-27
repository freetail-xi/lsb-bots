# Fresh start: bots begin as players, and the pool row is the card

Design only. No C++ in this pass. Facts are cited `file:line`. Rows marked **ASSUMPTION** are not in the sources.

The live `settings/bots.lua` and any non-default `settings/main.lua` or `settings/map.lua` are not in these trees. Rates below are the defaults in `server-grokbuild`.

## 1. The reset

At go-live every bot character (pool, Keystone, JP) becomes a new player. `bot_pool.job`, `bot_pool.level`, and `bot_pool.subjob` stay the **card** and are not the character's level. The pool SQL already stores that card: 500 pool rows at mixed jobs and levels (`server-grokbuild/modules/bots/new-bots-500.sql:1-31`), 25 Keystone rows at 75 with `key_bot = 1` (`server-key-bots/modules/bots/new-key-bots-25.sql:1-37`), 18 JP rows at 75 with `key_bot = 2` (`server-key-bots/modules/bots/new-jp-bots-18.sql:1-38`). Cohort `0` pool, `1` Keystone, `2` JP (`lsb-bots-job-sync/bot_pool.cpp:242`, `bots.h:356-357`).

`createCharacter` today writes the card onto the character: it sets `char_stats.mjob` from `bot_pool.job`, then `jobLevelQueries` sets that job's level, its unlock bit, and `genkai = GREATEST(genkai, level)`, then `char_stats.mlvl` (`bot_pool.cpp:86-154`). A new character row from the insert trigger starts at the six starting jobs unlocked (`unlocked` default 126, those six columns default 1, `genkai` 50, advanced jobs 0) (`server-grokbuild/sql/char_jobs.sql:13-39`, `sql/triggers.sql:88-103`). The pool insert then overwrites one job and the cap. Fresh start must not do that overwrite.

`loadPool` with `JOB_CHANGE` uses `char_stats.mlvl` when it is above 0, and the pool level only as a fallback (`bot_pool.cpp:254-260`). With `JOB_CHANGE` off it uses `GREATEST(s.mlvl, b.level)` (`bot_pool.cpp:265-268`). The second form would put a reset character back at the card level. `FRESH_START` uses the live `mlvl` form either way.

### What the character loses and what a new player has

Login calls `xi.player.charCreate` when the character does not have the New Adventurer title (`server-grokbuild/src/map/lua/luautils.cpp:2662-2666`, `scripts/globals/player.lua:157-161`). The SQL clears that title and the bags. The first login after the reset is what grants starter gear, the nation map, the six job-gesture key items, fame, `START_GIL`, and the title. The SQL does the parts `charCreate` does not touch (jobs, missions, quests, skills, spells).

| Piece | Fresh-start value | Source |
| --- | --- | --- |
| Main job and level | Chosen starting job, level 1. `char_stats.mjob` that job, `mlvl` 1, `sjob` 0. `slvl` left at the column default 1 | `char_stats.sql:18-26`. New-character insert only writes `mjob` (`login_helpers.cpp:638`) |
| All six starting jobs | Level 1, unlock bits for jobs 1–6 only (`unlocked` 126 = `1<<1` … `1<<6`) | `char_jobs.sql:15-22`. Bit write is `1u << job` (`bot_pool.cpp:152`) |
| Advanced jobs | Level 0, bits clear. Not unlocked, because `ADVANCED_JOB_LEVEL` is 30, not 0 | `char_jobs.sql:23-38`. Unlock-all only when the setting is 0 (`player.lua:89-94`, `main.lua:118`) |
| Subjob | None. Not unlocked. `SUBJOB_QUEST_LEVEL` is 18, not 0 | `main.lua:117`, `player.lua:96-99` |
| Genkai | 50. A card level of 75 must not raise it. `jobLevelQueries` does `GREATEST(genkai, level)` today | `char_jobs.sql:16`, `bot_pool.cpp:45-66`, `main.lua:109` |
| Job exp, merits, limit points | All zero, mode 0 | `char_exp.sql:13-40` |
| Skills | No `char_skills` rows. Combat skill rises only through `TrySkillUP` | `char_skills` deleted in `triggers.sql:75`. Formula `charutils.cpp:3850-3870` |
| Spells, blue set, abilities, weaponskills | Blobs and `char_spells` empty. No free spell list and no Corsair rolls | `chars.sql:32-34`. Grants today: `bot_gear.cpp:419-438`, `443-461`, `1206-1212` |
| Gear and inventory | Every item row deleted, then one empty inventory row. First login adds race body/hands/legs/feet, the job's onion weapon (WHM/BLM/RDM also get one scroll), the nation ring when the race's home nation matches, and the nation area map | `player.lua:10-80`. `charCreate` does not delete existing items (`player.lua:51-64`) |
| Gil | 0 in the wipe, then `START_GIL` (10) on that first login if gil is lower | `main.lua:113`, `player.lua:139-141` |
| Key items | Blob cleared. First login adds the one nation map and the six job gestures. Not all maps (`ALL_MAPS` is 0). Not outpost warps (`UNLOCK_OUTPOST_WARPS` is 0) | `player.lua:66-76`, `101-119`. `main.lua:119-120` |
| Missions and rank | `chars.missions` cleared. Ranks back to 1, rank points 0. Fame 0 so `charCreate` can apply the starting fame | `chars.sql:26`, `char_profile.sql:15-21`, `player.lua:82-87` (70 to the start nation, 30 to the race's home nation) |
| Quests, char vars, assault, campaign, eminence | Blobs and `char_vars` cleared. `charCreate` rewrites the four intro vars and the new-player flag | `chars.sql:27-31`, `player.lua:149-153` |
| Fame (other areas) | Norg, Abyssea, Adoulin, Unity leader back to 0 | `char_profile.sql:22-33` |
| Home point and position | Home zone and position set to the start city below. `pos_prevzone` 0, `moghouse` 0, `playtime` 0 | `chars.sql:13-37`. `charCreate` calls `setHomePoint` only when `NEW_CHARACTER_CUTSCENE` is 0; the default is 1 (`player.lua:143-146`, `main.lua:115`) |
| Registered homepoints, survival guides, outposts, waypoints | `char_unlocks` back to a fresh row (blobs null, counters 0) | `char_unlocks.sql:3-25` |
| Titles | Blob cleared so New Adventurer is absent and `charCreate` runs, then adds that title | `luautils.cpp:2664`, `player.lua:148` |
| Bags | Inventory 30, safe 50, locker 0, satchel 0, sack 0. Wardrobes stay at the schema default 80. That default is already what a new row gets; it is not the bot grant to 80 inventory | `char_storage.sql:13-28`, `main.lua:114`, `player.lua:125-129` |
| Linkshell membership | Rows in `linkshells` stay. Pearls are items, so the wipe removes them. `linkshellUpkeep` calls `addLinkpearl` when the pearl is missing | `bot_linkshell.cpp:279-296` |
| Linkshell pearls to players, accounts | Not part of the wipe. Accounts stay (`bot<accid>`, password `!`) | `bot_pool.cpp:128-131` |

Also delete, for these charids only: `char_effects`, `char_equip_saved`, `char_recast`, `char_merit`, `char_job_points`, `char_pet`, `char_monstrosity`, `char_style`, `char_fishing_contest_history`, `accounts_sessions`, `accounts_parties`. The delete trigger already lists the character-owned tables (`triggers.sql:52-86`). Do not delete `chars`, `char_look`, `accounts`, or `bot_pool`.

`char_history` is reinserted as a fresh row (the insert trigger creates one, `triggers.sql:95`). **ASSUMPTION:** nothing in `char_history` is needed for the card.

### Bot-side state

| Field | Reset |
| --- | --- |
| `job`, `level`, `subjob` | Kept. This is the card. Never overwritten by a level-up |
| `start_job`, `start_zone` | New columns. Written once, when `start_job` is 0, so a re-run does not roll a different job |
| `race`, `face`, `size`, `nation`, `personality`, `chattiness`, `key_bot`, `enabled`, `name`, `charid`, `accid` | Kept |
| `play_style` | Kept. If NULL, set once to `0`, `1`, or `2` with the same three-way roll catch-up uses (`bot_pool.cpp:1044-1056`). Names: casual, regular, hardcore (`bot_pool.cpp:980`) |
| `diary` | Cleared. It stores the old life (`noteEvent`, `bot_pool.cpp:918-941`) |
| `last_seen` | NULL. A non-null value is what catch-up pays out (`bot_pool.cpp:1026-1042`) |
| `owner_port`, `handoff_zone`, `handoff_at`, `handoff_from` | 0, so a reset bot is not stuck on another map (`bot_pool.cpp:204-207`) |
| Position columns on `bot_pool` | Kept when `zone` is already the start city. Otherwise `zone` becomes `start_zone` and the point is `0,0,0`. Login already moves an origin point onto a real spot and copies it into `chars.home_*` (`bot_module.cpp:2440-2451`) |

### Starting job

Jobs 1–6 are the only legal creation jobs (`login_helpers.cpp:732-734`). If the card job is one of those, `start_job` is the card job. Otherwise pick from the six by `raceFavors` (`bot_gear.cpp:597-610`), and if the race favours none of them (Hume, races 1 and 2) use the role default. Favoured starting jobs, first match in the role-default order wins:

| Race | Favoured jobs that are starting jobs | `raceFavors` |
| --- | --- | --- |
| Elvaan 3, 4 | WAR, WHM, RDM | WAR, PLD, DRG, WHM, RDM |
| Tarutaru 5, 6 | BLM, WHM, RDM | BLM, WHM, RDM, SMN |
| Mithra 7 | THF, WAR | THF, NIN, RNG, WAR |
| Galka 8 | WAR, MNK | WAR, MNK, DRK, SAM |

Role default when the race favours none of the six, or to order the favoured list. Role numbers match `keyRole` where it applies (`bots.h:296-314`); the other rows follow `supportOptions` (`bot_gear.cpp:567-594`).

| Card job | Start |
| --- | --- |
| WAR MNK WHM BLM RDM THF | That job |
| PLD, NIN, RUN | WAR |
| DRK, SAM, DRG, BST, PUP, BLU | WAR, except Galka uses MNK |
| BRD, COR, SCH, GEO | RDM |
| RNG, DNC | THF |
| SMN | BLM |

Worked card: 75 DRK / 37 SAM. DRK is not a starting job. A Galka starts MNK. Anyone else starts WAR. SAM is the second goal, not the start.

### Start city by nation

Nation is `chars.nation`: 0 San d'Oria, 1 Bastok, 2 Windurst (`bot_world.cpp:59`). A new player is placed in a random city of that nation (`login_helpers.cpp:746-772`). A re-runnable reset cannot re-roll. Use the pool's current zone when it is already that nation's city in the pool data, otherwise the city the pool SQL and the activity code already treat as home.

| Nation | `start_zone` | Name in the sources |
| --- | --- | --- |
| 0 | 230 | Southern San d'Oria. Pool default (`bot_pool.cpp:183`). Activity town list (`JOB_Z1_NOTES.md:23`) |
| 1 | 235 | Bastok Markets. Same notes, and the key/JP SQL rows use it |
| 2 | 241 | Windurst Woods. Same |

Solo levels then leave that city for the nation's two starter zones: 100/101 Ronfaure, 106/107 Gustaberg, 115/116 Sarutabaruta (`bot_world.cpp:59-64`, `soloPlace` at `236-238`).

### SQL plan (re-runnable, one backup)

Run with the map down, after `DELETE` of these charids from `accounts_sessions` and `accounts_parties` (the module already does that on shutdown, `bot_pool.cpp:625-637`).

1. Once: `CREATE TABLE IF NOT EXISTS bot_fs_backup_<table> AS SELECT ...` for `bot_pool` and every character table joined to `bot_pool.charid`. If the backup table exists, do not replace it. A second run resets characters again and must not destroy the pre-reset copy.
2. `ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS start_job tinyint unsigned NOT NULL DEFAULT 0, ADD COLUMN IF NOT EXISTS start_zone smallint unsigned NOT NULL DEFAULT 0`.
3. `UPDATE bot_pool SET start_job = <table above>, start_zone = <table above> WHERE start_job = 0`. Do not change `job`, `level`, or `subjob`.
4. For each bot `charid`, set `char_stats` to main job `start_job`, level 1, sub 0; replace `char_jobs` with the schema default and leave all six starting jobs at 1; zero `char_exp`; reset `char_profile` ranks and fame; reset `char_storage` inventory to 30 and satchel/locker/sack to 0; replace `char_unlocks` and `char_history` with fresh rows; delete skill, spell, merit, job-point, effect, recast, pet, monstrosity, style, fishing-history, and saved-equip rows; delete inventory item rows and insert one empty `char_inventory` row; set `chars` position and home to `start_zone` (pool coordinates when the pool zone already matches, otherwise `0,0,0`); set `missions`, `quests`, `keyitems`, `titles`, `abilities`, `weaponskills`, `set_blue_spells`, `eminence`, `assault`, `campaign` to NULL; set `playtime` 0.
5. `UPDATE bot_pool SET diary = NULL, last_seen = NULL, owner_port = 0, handoff_zone = 0, handoff_at = 0, handoff_from = 0`. Leave `play_style` unless it is NULL, in which case set it once.
6. Restart the map with `FRESH_START` already true. The first login of each bot runs `charCreate` because the title is gone.

A second run repeats steps 4–5 and does not roll `start_job` again. It does wipe progress made after go-live. That is the point of a re-runnable reset, and it is why the backup is taken only once.

## 2. Grants that stay off

`FRESH_START` is one bool, default false, read like the other `bots.*` switches (`settingOr` in `bots.h`). When it is true it forces the player path below, whatever the individual keys say. When it is false, nothing in this design runs.

| Grant today | Switch it hides behind | What `FRESH_START` forces |
| --- | --- | --- |
| Character created at the card's job and level | none. `createCharacter` (`bot_pool.cpp:137-154`) | Create at `start_job` level 1. Do not run `jobLevelQueries` at the card level. Do not set `genkai` from the card |
| Catch-up exp on login | `bots.CATCH_UP` (`bot_pool.cpp:1013-1016`). Example file has it true (`settings/bots.lua.example:21`). Pays up to 3 days at 1, 2, or 4 levels per day at level 20 (`bot_pool.cpp:974-978`) | Off. `catchUp` returns 0 |
| `capAllSkills` every prepare | none. The script is unconditional (`bot_gear.cpp:1194`). The Lua writes skill 5000 then caps to the job (`lua_base_entity.cpp:11148-11168`) | Do not call it. Skills move only by `TrySkillUP` |
| `setNewPlayer(false)` in that same script | none (`bot_gear.cpp:1194`) | Leave the new-player flag. The server drops the icon after `NEW_ADVENTURER_PLAYTIME_LIMIT` hours (240) (`main.lua:116`) |
| Every main-job and sub-job spell, and blue magic, with no scroll | none. `learnSpells` / `setBlueMagic` (`bot_gear.cpp:419-480`), called from `prepare` (`1160-1161`) | Off. Scrolls come from a vendor or a drop. Cure is 67 gil at Kususu (`scripts/zones/Port_Windurst/npcs/Kususu.lua:11`) and Regine (`Port_San_dOria/npcs/Regine.lua:69`); Cure and Cure II are 68 and 650 at Sororo (`Bastok_Markets/npcs/Sororo.lua:12-13`) |
| Corsair roll abilities | none. The roll loop is in `prepare` (`bot_gear.cpp:1206-1212`) | Off. Rolls come from the job, the way a player learns them |
| Subjob unlocked and set to the main's level | The script runs only when `JOB_CHANGE` is false (`bot_gear.cpp:501-527`) | Off even if `JOB_CHANGE` is false. Subjob waits for the quest |
| `ensureLevel` sets the unlock bit and level 1 | `bots.PLAYER_JOBS` false does that (`bot_gear.cpp:880-899`). True refuses a locked job (`1502-1517`) | Force `PLAYER_JOBS` true. A locked job is not granted |
| Inventory grown to 80 | `bots.PLAYER_BAGS` false (`bot_gear.cpp:1197-1203`, `kBagSize` 80 at `bot_gear.cpp:68`) | Force `PLAYER_BAGS` true. Size stays 30 until Gobbiebag |
| Gear, ammo, ninja tools, medicine, gathering tools | `bots.PLAYER_ITEMS` false grants them in `prepare` and `restock` (`bot_gear.cpp:1243-1262`, `1327-1438`). The list is `JOB_GR_NOTES.md:7-15` | Force `PLAYER_ITEMS` true. Missed bids are not granted (`bot_auction.cpp` comments at `bots.h:1221-1226`) |
| Instant zone change | `travel()` is the teleport. `MOVE_MISSIONS` false keeps it; true walks zone lines (`bots.h:189-205`, `bot_route.cpp:2-4`) | Do not call `travel()` for a goal, a mission, or the hourglass. Walk zone lines (`MOVE_MISSIONS`), register one homepoint on the way (`MOVE_TOUCH`), and pay for one warp only when the bot can (`MOVE_WARPS`). The job text groups `MOVE_*` with the grants. In this tree `MOVE_*` is the player walk and `travel()` is the grant. `FRESH_START` turns the grant off |
| Login placed on a level camp | `CAMP_CHANCE` 70 (`settings/bots.lua.example:25`) | 0 while `FRESH_START` is on, so a card level cannot place the body. They appear in the start city, then `soloPlace` if they are under `SOLO_BELOW` |

Left on, on purpose: `addLinkpearl` in `linkshellUpkeep` (`bot_linkshell.cpp:286-296`). A pearl is not sold or dropped (`JOB_GR_NOTES.md:26`). The shells are how the cohorts stay cohorts.

`SHOP_GIL_RESERVE` is 1000 (`settings/bots.lua.example:55`) and `START_GIL` is 10. A fresh bot cannot buy a 67 gil scroll until that reserve is lowered. `FRESH_START` forces `SHOP_GIL_RESERVE` to 0 and leaves `SHOP_GIL_SHARE` (30) as the cap on one purchase. **ASSUMPTION:** gil from kills at `GIL_RATE` 1.0 (`main.lua:123`) is enough to buy Cure before the first party. The design does not add a gil grant.

## 3. The goal planner

New `bot_goals.cpp`, declared from `bots.h`, called at the start of `think` (`bot_module.cpp:1098`) only when `FRESH_START` is on. It does not fight, shop, or talk. It picks one current goal and calls the function that already does that work.

The card is `bot_pool.job` (home), `bot_pool.level` (home level), `bot_pool.subjob` (support, NULL if unset) (`bot_pool.cpp:180-198`). `ensurePlan` already treats a non-null `subjob` as the support job (`bot_gear.cpp:730-737`). NULL support uses `supportOptions` (`bot_gear.cpp:567-594`). The support goal level is the card's sub level when the column is set, otherwise half the card main level, which is what `SUBJOB_RATIO` 1 means (`map.lua:185-190`: 1 is half, so 75/37). The displayed sub level is `m_mlvl >> 1` when the stored sub is higher (`battle_entity.cpp:1838-1845`).

### Order for 75 DRK / 37 SAM

Genkai starts at 50 and is one number for the character (`char_entity.h:86`, `setLevelCap` at `lua_base_entity.cpp:7533-7551`). A job at the cap stops gaining levels (`charutils.cpp:5206-5208`). SAM 37 never touches the cap. DRK does, at 50, 55, 60, 65, and 70.

| Step | Goal | Done when |
| --- | --- | --- |
| 1 | Starting job (WAR, or MNK for a Galka) from 1 to 18 | That job's `char_jobs` column is 18 |
| 2 | Subjob quest. One of the two, never both | `unlockJob(0)` has run. The Old Lady (`scripts/quests/otherAreas/The_Old_Lady.lua:36`) or Elder Memories (`Elder_Memories.lua:36`). Each requires main level ≥ `SUBJOB_QUEST_LEVEL` and the other quest still available |
| 3 | Same starting job from 18 to 30 | Column is 30. `ADVANCED_JOB_LEVEL` is 30 (`main.lua:118`) |
| 4 | Unlock DRK. Blade of Darkness, Gumbah, then 100 Chaosbringer kills, then Beadeaux | `unlockJob(DRK)` at `Blade_of_Darkness.lua:88`. Steps already listed (`JOB_JU_NOTES.md:37-43`) |
| 5 | Unlock SAM. Forge Your Destiny in Norg, then the three-Vana-day wait | `unlockJob(SAM)` at `Forge_Your_Destiny.lua:206`. Wait is 10368 seconds (`JOB_JU_NOTES.md:64-73`) |
| 6 | DRK to 50 | DRK column is 50 and genkai is still 50 |
| 7 | Limit break 1. In Defiant Challenge. Maat, level exactly 50, cap exactly 50 | `setLevelCap(55)` (`LB01_In_Defiant_Challenge.lua:143`). Accept check `87-88` |
| 8 | DRK to 55, then LB2 (level ≥ 51, cap to 60) | `LB02_Atop_the_Highest_Mountains.lua:37`, `:86` |
| 9 | DRK to 60, then LB3 (level ≥ 56, cap to 65) | `LB03_Whence_Blows_the_wind.lua:35`, `:84` |
| 10 | DRK to 65, then LB4 (level ≥ 61, cap to 70) | `LB04_Riding_on_the_clouds.lua:55`, `:131` |
| 11 | DRK to 66 with cap 70, then Maat. Shattering Stars. Main job must be one of the old jobs, level ≥ 66, cap exactly 70 | `LB05_1_Shattering_Stars.lua:60-63`. Win sets cap 75 (`:145`) and the `maatsCap` bit for that job (`:41-45`) |
| 12 | DRK to the card level (75) | DRK column is the card level |
| 13 | SAM to the card sub level (37), as a main, with the starting job or DRK as the sub | SAM column is 37 |

SAM 37 can run any time after step 5 while DRK is blocked on a limit break. The planner prefers the blocked job's break when the party can do it, and levels the other card job when the break needs a piece or a fight the bot does not have.

A card whose home job is already a starting job skips steps 4 and 5. Its level goal is that job to the card level, with the same genkai gates at 50, 55, 60, 65, and 70. Support is still stepped to 18, the subjob quest, then the support job up to the card sub level.

Limit breaks past 75 (cap 80 through 99, `LB06`–`LB10`) are not on a card whose stored level is 75 or below. The pool files stop at 75. `MAX_LEVEL` is 99 (`main.lua:110`). **ASSUMPTION:** a card of 75 does not continue to 99.

### What else is woven in

These are not a separate ladder. They are checked between level goals.

| Need | When it becomes the current goal | Existing code it calls |
| --- | --- | --- |
| A party | Level ≥ `SOLO_BELOW` (10, `settings/bots.lua.example:32`) and the bot is free | `formParties`. One invite per 4 seconds, tank then healer from level 15 then support then damage (`bot_module.cpp:52-56`, `JOB_V_NOTES.md:9-11`). Band is `PARTY_LEVEL_SPREAD` 3 |
| A camp | The party is full, or a player said to head out | Camp table when `CAMP_TABLE` is on. Targets are the row whose middle is just above the average (`JOB_Y_NOTES.md:18-19`). Bot parties leave when they outgrow the row |
| Solo | Under `SOLO_BELOW`, or the level goal is a job under that | `soloPlace` and the solo activity. `SOLO_ACTIVE` hunts with no player in the zone (`bot_module.cpp:1085-1088`) |
| A scroll or a piece of gear | The current job can cast a spell it does not know, or `considerWants` finds a missing piece | Vendor, synth, gather, fish, farm, in that order (`JOB_GR_NOTES.md:33-38`). No `addItem` |
| A bigger bag | Inventory has fewer than 5 free slots (`JOB_Z1_NOTES.md:20`) or a Gobbiebag step matches size and fame | Bluffnix walk (`JOB_IQ_NOTES.md:7-38`). Today only a key bot walks it. The planner sends any bot |
| Crystals, craft, fish | `play_style` allows it, and no unlock or limit break is ready | Activity weights (`JOB_Z1_NOTES.md:24`). Fish and craft already buy their own supplies when `SHOPPING` is on |
| Nation missions | After level 10, for a bot whose mission log is still on 1-1 through 1-3 | `onMission` (`JOB_MS_NOTES.md`). Today a bot who is not Keystone or JP never keeps a trip (`JOB_MS_NOTES.md:7`). Under `FRESH_START` the mission goal may call it for a pool bot |
| Rank bar | The next mission needs rank and `MISSION_RANK` is on | Crystal trades (`bots.h:240-243`) |

`play_style` does not change exp today. It only changes catch-up (`levelsPerDay`, `bot_pool.cpp:988-991`), and catch-up is off. The planner uses it as a weight on the activity roll:

| Style | Value | While a level goal is current |
| --- | --- | --- |
| Casual | 0 | Seeking, fish, craft, gather, and bazaar keep their weights. Solo and farm are halved. A finished activity waits the full 3 minutes (`kActivityGap`, cited as 3 minutes in `JOB_Z1_NOTES.md:20`) and then one more 3 minutes |
| Regular | 1 | The built-in weights: solo 22, farm 14, gather 12, fish 8, craft 8, seeking 36 (`JOB_Z1_NOTES.md:24`) |
| Hardcore | 2 | Solo and farm doubled. Fish, craft, and bazaar set to 0 until the current goal is a break or an unlock that is blocked. The 3 minute gap stays |

**ASSUMPTION:** those multipliers are new. Nothing in the module reads `play_style` except catch-up.

### How a goal picks code, and how a block works

| Goal kind | Call |
| --- | --- |
| Level, under 10 | Activity `Solo`, spot from `soloPlace` |
| Level, 10 or more, no party | Activity `Seeking`, then accept `formParties` |
| Level, in a party | Do not pick an activity. The camp and pull code already runs |
| Buy or hunt an item | `considerWants` / `startFarm` / the shop walk. The goal stays current |
| Subjob, job unlock, limit break, mission | The mission runner (`runFact`: talk, trade, zone-in, NM, battlefield). Job rows already live in `bots::ju::kSteps` (`JOB_JU_NOTES.md:5`) |
| Bag | The Gobbiebag walk in `bot_bags.cpp` |
| Change to the goal's job | `takeJob`, which already refuses a locked job when `PLAYER_JOBS` is on (`bot_gear.cpp:1502-1512`) |

A goal is blocked when the runner logs `no source`, `no path`, `NPC not found`, or the fight needs a party the bot is not in. The existing job walk already waits an hour on `no source` (`JOB_JU_NOTES.md:23`) and drops a timed step so missions can run (`JOB_JU_NOTES.md:17`). The planner copies that: set `blocked_until` an hour ahead, diary one line, and return to the latest level goal that is not itself blocked. A party-only fight (Save the Children, Holy Crest, Maat) stays blocked until `formParties` has six, or a real player is in the party. It does not grant the win.

Norg for SAM, Jeuno for the limit breaks, and the expansion zones for the jobs in section 4 are not given a teleport. If the zone is not reachable on foot or by a warp the bot has registered, the goal stays blocked and the level goal continues. **ASSUMPTION:** the ship and airship rides are not in the mission runner yet. They are a gap, not a grant.

## 4. Gaps to build

Each one is its own switch, testable with `FRESH_START` off except the first. Files are the bot module unless noted.

### Job A. Reset SQL and `FRESH_START`

| | |
| --- | --- |
| Files | New `modules/bots/fresh-start.sql` (the plan in section 1). `bots.h` (`freshStartOn`). `bot_pool.cpp` `createCharacter` and `loadPool`. `bot_gear.cpp` `prepare`, `restock`, `subJobScript`, `ensureLevel`. `bot_module.cpp` login so it does not call `catchUp` and does not pre-add the New Adventurer title for a starting job (`bot_module.cpp:2375-2386` already special-cases non-starting jobs) |
| Settings | `bots.FRESH_START`. Forces section 2 |
| Test alone | One copied character. SQL twice: the backup is unchanged the second time, `start_job` is unchanged, `char_jobs.genkai` is 50, inventory is the starter set after one login, diary is empty |
| Risk | Running the SQL with the map up leaves a loaded character writing the old level back. `charCreate` will not strip gear the SQL failed to delete |

### Job B. Goal planner

| | |
| --- | --- |
| Files | New `bot_goals.cpp`. `bots.h` goal fields. `bot_ai.cpp` `think`, before the activity roll. `bot_gear.cpp` `reviewJob` so a `FRESH_START` bot's home job is the card, not a random extra (`ensurePlan`, `bot_gear.cpp:715-764`) |
| Settings | `bots.GOALS`, default false. Requires `FRESH_START` for the card to mean anything. On its own it can still print the list for one named bot |
| Test alone | A 75 DRK / 37 SAM row with `start_job` WAR at level 1. Log shows step 1, then no job grant and no exp grant. Killing a mob raises only WAR |
| Risk | `reviewJob` will still roll extras if `JOB_CHANGE` is on and this job forgets to override it. The card has two jobs, not two random extras |

### Job C. Skills and scrolls

| | |
| --- | --- |
| Files | `bot_gear.cpp` `prepare` (skip `capAllSkills`, `learnSpells`, `setBlueMagic`, the roll loop). `bot_ai.cpp` `considerWants` so a missing spell adds its scroll to the want list. Shop data already has the scrolls (`bot_shops_data.h`) |
| Settings | `bots.NATURAL_MAGIC`, default false. `FRESH_START` forces it on |
| Test alone | A WHM 5 with the flag on: no spell rows until a scroll is bought or dropped, weapon skill at 0 until hits land, `TrySkillUP` lines only |
| Risk | `capAllSkills` also pushes the skill packet (`lua_base_entity.cpp:11171-11172`). Skipping it must still send a skill update when a real skill-up happens, or the client shows a stale 0 |

### Job D. Subjob quest

| | |
| --- | --- |
| Files | `bot_mission.cpp` (same runner as job unlocks). New rows next to `kSteps`, or a `kSubjob` table. `bot_gear.cpp` so nothing calls `unlockJob(0)` except the quest script |
| Settings | `bots.SUBJOB_QUEST`, default false |
| Test alone | A level 18 starter with the other quest untouched. One bot walks Mhaura (Vera, rabbit tail / dhalmel saliva / bloody robe, `The_Old_Lady.lua:13-17`). Another walks Selbina (Isacio, `Elder_Memories.lua:13-17`). A bot who has started one is not offered the other (`The_Old_Lady.lua:27-28`) |
| Risk | The two quests are mutually exclusive. A re-run that only clears some char vars can lock both |

### Job E. Limit breaks and Maat

| | |
| --- | --- |
| Files | `bot_mission.cpp` rows for LB1–LB4 (trade and key-item fetches) and LB5 (Maat battlefield). Reuse the BCNM runner (`MISSION_BCNM`, `bots.h:284-287`). `bot_goals.cpp` reads `char_jobs.genkai` |
| Settings | `bots.LIMIT_BREAKS`, default false. Does not set `MAX_LEVEL` |
| Test alone | A real level 50 with cap 50, the items in the bag or on a known drop. After the turn-in, `genkai` is 55 (`LB01`). Maat: a party of bots at 66 with cap 70, one old job, win sets cap 75 and `maatsCap` (`LB05_1_Shattering_Stars.lua:37-45`) |
| Risk | LB1's accept check is level exactly 50 and cap exactly 50 (`LB01:87-88`). A bot who is 51 with cap 50 cannot start it. The planner has to hit 50 and stop. Maat is only for main jobs 1–15 (`LB05:60`) |

### Job F. The seven job unlocks and the expansion doors

JU already walks PLD, DRK, BST, BRD, RNG, SAM, NIN, DRG, SMN for key bots (`JOB_JU_NOTES.md:29-102`). These seven have no rows (`JOB_JU_NOTES.md:104-114`).

| Job | Quest | Unlock line | Door in front of it |
| --- | --- | --- | --- |
| BLU | An Empty Vessel | `An_Empty_Vessel.lua:186` | Boarding permit. The Road to Aht Urhgan gives it (`The_Road_to_Aht_Urhgan.lua:88`, `:97-102` is the 500000 gil path). ToAU mission 1 then requires the permit (`01_Land_of_Sacred_Serpents.lua:20-24`). `ENABLE_TOAU` is 1 (`main.lua:30`) |
| COR | Luck of the Draw | `Luck_of_the_Draw.lua:129` | Same permit |
| PUP | No Strings Attached | `No_Strings_Attached.lua:140` | Same permit |
| DNC | Lakeside Minuet. Also `ENABLE_WOTG == 1` (`JOB_JU_NOTES.md:111`) | `Lakeside_Minuet.lua:110` | Cavernous Maws, and `ENABLE_WOTG` is 1 (`01_Cavernous_Maws.lua:24-25`, `main.lua:31`) |
| SCH | A Little Knowledge | `A_Little_Knowledge.lua:166` | Same maw |
| GEO | Dances with Luopans | `Dances_with_Luopans.lua:211` | Adoulin. `ENABLE_SOA` is 1 (`main.lua:36`). The JU note puts the NPC in Eastern Adoulin for RUN; GEO is the Adoulin quest file |
| RUN | Children of the Rune, Octavien | `Eastern_Adoulin/npcs/Octavien.lua` unlock at the line cited in `JOB_JU_NOTES.md:114` | Same Adoulin entry |

| | |
| --- | --- |
| Files | `bot_job_data.h`, `bot_mission.cpp`. One access chain per expansion, then the seven quests. Pool bots as well as key bots, when the card names the job |
| Settings | `bots.JOB_UNLOCKS_EX`, default false. Does not change `ENABLE_TOAU`, `ENABLE_WOTG`, or `ENABLE_SOA` |
| Test alone | One card per job, level 30 on a starting job, expansion flags already 1. Log `unlocked <job>` and no `has no unlock quest yet` |
| Risk | The 500000 gil permit is a skip, not the quest. The planner uses the item turn-ins (`The_Road_to_Aht_Urhgan.lua:14-36`) unless gil is already there. Adoulin and the maw are easy to "solve" with `travel()`. Job A has to be in first |

### Job G. Starter-zone crowd

| | |
| --- | --- |
| Files | `bot_module.cpp` login and `balance`. `bot_world.cpp` `soloPlace`. `bot_ai.cpp` so a party under a new level ceiling may camp with no real player in the zone. Today `active` is false without a player, unless the bot is under `SOLO_BELOW` in a starter zone (`bot_module.cpp:1085-1089`) |
| Settings | `bots.CROWD`. `LOGIN_INTERVAL` is already 8 seconds (`settings/bots.lua.example:13`). `CROWD` adds a per-nation cap: no more than a third of `MAX_ONLINE` in one nation's two starter zones. **ASSUMPTION:** a third is the right split. The three nations are not equal in the pool SQL; the cap is what keeps one city from taking every login |
| Test alone | 30 level-1 bots, `CROWD` on, no other players. Logins at least 8 seconds apart. West and East of each nation both used. A party of level 12 camps in Gustaberg with no player there, and a party of level 40 does not |
| Risk | `SOLO_ACTIVE` plus 79 online bots in six zones is the tick cost in section 5. The level ceiling for unattended camps has to stay low |

### Job H. Pool missions and Gobbiebag

| | |
| --- | --- |
| Files | `bot_mission.cpp` `missionBot` / `onMission`, which return unless `endgameBot` (`JOB_MS_NOTES.md:7`, `bot_mission.cpp` gate cited there). `bot_bags.cpp`, which walks Bluffnix only for a key bot (`JOB_IQ_NOTES.md:3`) |
| Settings | `bots.POOL_ERRANDS`, default false |
| Test alone | A pool bot ( `key_bot` 0 ) at level 12 accepts San d'Oria 1-1. A pool bot with 30 slots and Jeuno fame rank 1 finishes Gobbiebag I (dhalmel leather, steel ingot, linen cloth, peridot, `JOB_IQ_NOTES.md:29`) and inventory becomes 35 |
| Risk | 500 bots all starting 1-1 on the same guard. `CROWD` has to spread nations, and the mission walk needs the same one-party-at-the-NPC queue the key bots already use (`JOB_MS_NOTES.md:19`) |

### Job I. Cohort endgame stays asleep

| | |
| --- | --- |
| Files | `bot_eg.cpp`, `bot_hourglass.cpp`, `bot_keyalliance.cpp`. The duty checks (`DYNAMIS`, `SKY`, `SEA`, `DYNA_HOURGLASS`, `KEY_ALLIANCE`) gain one extra condition under `FRESH_START`: at least six members of that cohort at the duty's level, counted from `char_stats`, not from the card |
| Settings | `bots.ENDGAME_WAKE`, default false. The existing duty switches stay the master off-switch |
| Test alone | 25 Keystone bots at level 1 with `DYNAMIS` true: no hourglass errand, no Trail Markings walk. Set six of them to 75 without touching the others: those six may enter, the level 1s may not |
| Risk | `KEY_BOTS_POOL` fills key flags by highest level (`settings/bots.lua.example:135`). After a reset every level is 1, so a later fill must not steal `key_bot` off the SQL's 25. `flagKeyBots` only sets the flag, it does not clear one (`bots.h:1073`). Do not run a fill that adds pool bots into the cohort |

### Job J. Gil and the early shop

| | |
| --- | --- |
| Files | `bot_shop.cpp` reserve check. No new items |
| Settings | The `FRESH_START` override of `SHOP_GIL_RESERVE` to 0 (section 2). This job is the one that implements that override on its own switch `bots.SMALL_PURSE` so it can be tested without a full reset |
| Test alone | A bot with 80 gil and reserve forced to 0 buys one Cure scroll and stops. The same bot with reserve 1000 buys nothing |
| Risk | `SHOP_GIL_SHARE` 30 of 80 gil is 24, which will not pay 67. The share has to be allowed to spend the whole purse when the purse is under the reserve's old value of 1000. Otherwise the override does nothing |

## 5. Pacing and what the zones look like

Combat exp is multiplied by `map.EXP_RATE`, and only when the exp is not from a script (`charutils.cpp:5060-5064`). Catch-up passes `fromScripts` true, so it never used this rate (`bot_pool.cpp:1107-1109`). Both defaults are 1.0 (`settings/default/map.lua:69`, `settings/default/main.lua:126`). Script exp (`main.EXP_RATE`) is not the camp.

Exp to the next level is `data/experience.yaml`, loaded as `experience().NextLevel` (`charutils.cpp:4451-4456`). Sum of `next_level` from 1 through N−1 is the exp to arrive at N:

| Arrive at | Exp |
| --- | --- |
| 10 | 13350 |
| 18 | 39750 |
| 30 | 100550 |
| 50 | 235550 |
| 75 | 801350 |

A party of 6 with no Signet keeps 0.35 of the mob's base (`experience_points.lua:71-76`). An even-match base in the 1–75 brackets is 200 (`scripts/data/experience_table.lua:30`, row 0). A camp pulls mobs at the party's average +1 through +5 (`JOB_Y_NOTES.md:15`). Row +3 is 260 in the 1–20 brackets and 300 in the 21–30 brackets (`experience_table.lua:27`). After the 0.35 share that is about 90 to 105 exp per kill per member, before a chain. Chains go from 1.0 to 1.5 (`experience_points.lua:42-50`).

**ASSUMPTION:** a camping party kills one such mob a minute, and the chain averages out to about 100 exp per member per kill. That is 6000 exp an hour of actual camping. Nothing in the module records kills per hour. At that rate, hours of camping (not calendar time):

| Arrive at | Hours camping at 6000 exp/hour |
| --- | --- |
| 18 | 7 |
| 30 | 17 |
| 50 | 39 |
| 75 | 134 |

Who is online limits the calendar. The example cap is `MAX_ONLINE` 36 pool bots (`settings/bots.lua.example:12`), plus 25 Keystone and 18 JP who do not use those slots (`bots.h` comments at `settings/bots.lua.example:136-139`, and `bot_module.cpp:782`). Pool sessions roll 20 to 120 minutes (`settings/bots.lua.example:19-20`). Keystone and JP stay up: JP has no spare roster (`bot_module.cpp:2350-2351`), and a key logout is replaced (`settings/bots.lua.example:136`).

A pool bot is online about 36/500 of the time if the cap stays full. **ASSUMPTION:** that fraction holds. Seventeen camping hours then take about ten days of calendar time for a pool bot who camps whenever it is online. A Keystone or JP bot who camped every minute it was online would see 30 in about a day and 75 in about six days. They will not. Quests, wipes, and the block hour sit inside those camping hours. Treat the Keystone figures as a floor: a couple of weeks to 30 if half the online time is camping, and the best part of a month to 50.

Above level 10 the current `active` flag is false when no real player is in the zone (`bot_module.cpp:1089`). Those bots stand idle. The calendar above is only true if a player is in the camp zone, or Job G lets low-level parties camp alone. Without that, everyone piles up at 10 until players show up.

`play_style` does not change this clock until Job B. Catch-up's 1, 2, and 4 levels a day (`bot_pool.cpp:978`) is the boost this design turns off.

| When | What a player walks into |
| --- | --- |
| Week 1 | Start cities, then the six starter zones. Levels mostly 1–15. The online set is at most 36 + 25 + 18, not 500. Logins are 8 seconds apart (`LOGIN_INTERVAL`). Under-10 bots hunt with no player (`SOLO_ACTIVE`). Parties of 10+ form only where a player is, until Job G |
| Month 1 | Keystone and JP in the 20s and 30s if they have had zones to camp. Pool bots lower, because of the 36-cap. First subjobs. First advanced-job unlocks among the bots who reached 30. Genkai still 50, so nobody is past 50. No Dynamis, no Sky, no Sea |
| Month 3 | First Maat wins among Keystone and JP if the breaks were walked. Card level 75 is possible for a bot who camped most of its online time after the cap was lifted. Most pool bots are still on the first job, in the 30s or 40s, or stuck at 50 waiting on Job E. Endgame duties still asleep until six of a cohort are at the duty's level (Job I) |

Tick cost. `think` runs once per online bot on the 400 ms logic tick (`map_constants.h:44-50`, armed at `bot_module.cpp:626-630`). The route search is budgeted at 2 ms and 8 plans because the same tick already walks every bot, and the comment sizes that for about 550 (`bots.h:226-237`). This design does not put 550 in one zone. It puts up to 79 in the six starter zones and three cities. A single bot step that takes more than 200 ms is already logged (`kSlowStep`, `bot_module.cpp:53`, check at `1027`). The risk is pathfinding and claim checks for dozens of level-1 bots on the same Ronfaure mobs, not the size of the pool table. Job G's per-nation cap and the existing `partiesCamping` spread (`JOB_Y_NOTES.md:18`) are what keep that tick inside 400 ms. `sortBags` is already one bot every few seconds (`bot_gear.cpp:1278-1279`).

## 6. Keystone and JP

They use the same reset and the same planner. `key_bot` is not cleared, so the 25 and the 18 stay the cohorts (`new-key-bots-25.sql:37`, `new-jp-bots-18.sql:38`).

| Rule | Stays |
| --- | --- |
| Who they party with | Their own cohort. `endgameBot` is the Keystone or JP check (`bots.h:947-949`). Pool bots are not pulled into those parties |
| Linkshell | Keystone and Yamato pearls are re-issued by `linkshellUpkeep` after the bag wipe (`bot_linkshell.cpp:284-296`). The shell rows are not deleted |
| Online | 25 and 18, outside `MAX_ONLINE` (`settings/bots.lua.example:136-139`) |
| Missions 1-1 through 1-3 | The runner they already have, once `MISSIONS` is on. That is early, not endgame |
| Sky, Sea, Dynamis, the hourglass, the cohort alliance entering an event | Off until Job I sees six members of that cohort at the level the duty needs. The switches `SKY`, `SEA`, `DYNAMIS`, `DYNA_HOURGLASS`, `KEY_ALLIANCE` still default false (`settings/bots.lua.example:131-146`). `FRESH_START` does not turn them on |

A Keystone bot at level 1 is a level-1 player who wears a Keystone pearl and will not enter Dynamis because nobody in the shell is at the level. The card still says 75.

## 7. Open questions

1. The running server's `map.EXP_RATE` is not in this tree. The calendar in section 5 uses the default 1.0. If the live rate is not 1, the hours scale by it.
2. Should a party under level 30 camp with no real player in the zone? Without that, the fresh start stops at 10 whenever the server is empty.
3. Pool bots walking 1-1 and Gobbiebag (Job H) will put 500 names on the same early quests. Should that stay key/JP only?
4. Cards stop at 75 in the SQL. Should a bot who finishes the card continue toward `MAX_LEVEL` 99, or stop?
5. Citizens (`CITIZENS`, default 0) are pool rows that never leave the city (`settings/bots.lua.example:113-116`). If that count is raised later, a citizen still gets the level-1 reset and then never works the card.
