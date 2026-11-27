# Job FA notes

Fresh start, Job A. `FRESH_START` defaults off. With it off, character creation, catch-up, grants, camps, and movement stay on the existing keys. The reset SQL does not run unless `@fs_apply` is set to 1 in that session.

The card stops at 75. This job does not change `MAX_LEVEL` and does not build a path to 99. `SHOP_GIL_RESERVE` is left for Job J. Scroll buying is left for Job C. The goal planner is left for Job B. Citizens are not sent to other cities. Pacing and starter-zone crowd caps are not in this job.

`settings/bots.lua` was not edited. Only `settings/bots.lua.example`.

## Switch off

`bots.h:193-196` `freshStartOn()` is `settingOr("bots.FRESH_START", false)`. Missing key is off.

When that is false:

- `bots.h:199-206` `catchUpOn()` is `settings::get("bots.CATCH_UP")`, the same read `catchUp` used before.
- `bots.h:210-217` `moveMissionsOn()` is still `missionsOn()` and `MOVE_MISSIONS`.
- `bots.h:219-237` `moveTouchOn()` and `moveWarpsOn()` are still that, and then their own keys.
- `bots.h:306-324` `playerItemsOn()`, `playerJobsOn()`, and `playerBagsOn()` are still their own keys, default false.
- `bot_pool.cpp:366-381` `loadPool` uses the live `mlvl` query only when `JOB_CHANGE` is on. Otherwise it still uses `GREATEST(s.mlvl, b.level)`.
- `bot_pool.cpp:245` `createCharacter` still runs `jobLevelQueries` at the pool job and level and sets `mlvl` to that level.
- `bot_gear.cpp:506` `subJobScript` still returns empty only when `JOB_CHANGE` is on.
- `bot_gear.cpp:1162-1166`, `1201-1203`, `1218` still cap skills, clear the new-player flag, learn spells, set blue magic, and grant Corsair rolls.
- `bot_module.cpp:1172` camp chance is still `CAMP_CHANCE` (example 70).
- `bot_module.cpp:2340` still calls `catchUp` when catch-up is on.
- `bot_module.cpp:2386` still pre-adds New Adventurer only for a non-starting job. The condition is unchanged.

## Switch on

`freshStartOn()` is what the helpers above consult.

- No catch-up, whatever `bots.CATCH_UP` says (`bots.h:201-203`, `bot_pool.cpp:1127-1129`). Login does not call `catchUp` (`bot_module.cpp:2339-2340`).
- `MOVE_MISSIONS`, `MOVE_TOUCH`, and `MOVE_WARPS` are on (`bots.h:212-214`, `225-226`, `235-236`). A trip that already exists walks zone lines, may register one homepoint, and may pay for one warp. The switch does not start missions, the hourglass, or endgame. Those still need their own keys.
- `PLAYER_ITEMS`, `PLAYER_JOBS`, and `PLAYER_BAGS` are on (`bots.h:309`, `316`, `323`). `prepare` and `restock` already branch on those helpers (`bot_gear.cpp:1208`, `1254`, `1343`, `1411`, `1434`, `881`, `1513`), so gear, ammo, tools, medicine, bag growth to 80, and level-1 job unlocks stay off.
- `subJobScript` returns empty even when `JOB_CHANGE` is false (`bot_gear.cpp:505-508`). No `unlockJob(0)` and no `setsLevel`.
- No `learnSpells`, no `setBlueMagic` (`bot_gear.cpp:1161-1166`). No `capAllSkills`, no `setNewPlayer(false)` (`bot_gear.cpp:1199-1203`). No Corsair roll grants (`bot_gear.cpp:1217-1218`).
- Camp roll is 0 (`bot_module.cpp:1171-1172`). A body under `SOLO_BELOW` still uses `soloPlace`. A higher live level stays at its pool home instead of a level camp.
- `loadPool` uses live `mlvl` even when `JOB_CHANGE` is off (`bot_pool.cpp:347`, `366-372`), so a reset level 1 is not replaced by the card level.
- `createCharacter` writes the card once if `card_job` is 0, chooses `start_job` / `start_zone` once if `start_job` is 0, and creates the character at that start job, level 1 (`bot_pool.cpp:89-131`, `183-217`, `244-247`). It does not run `jobLevelQueries`, so genkai stays the trigger default 50.
- A starting job still does not get New Adventurer pre-added (`bot_module.cpp:2380-2386`). After the SQL, `mjob` is a starting job, so the first login runs `charCreate` (starter gear, nation map, six job gestures, fame, `START_GIL`, the title).

The switch is global. Citizens are not wiped, but while it is on they also skip new spell grants, the skill cap, and item grants. Gear, level, and job they already have stay, because the SQL does not touch them and `PLAYER_ITEMS` does not delete a piece the bag already holds.

## Settings example

`settings/bots.lua.example:22-30` documents the switch and sets `FRESH_START = false`.

## Schema

`bot_pool.cpp:309-318`, same statements in `fresh-start-reset.sql:48-53`.

| Column | Meaning |
| --- | --- |
| `card_job` | Pool `job`, copied once. 0 means not copied yet. |
| `card_level` | `LEAST(level, 75)`. Not raised later. |
| `card_subjob` | Pool `subjob`, including NULL. |
| `card_sublevel` | Always NULL on the copy. The pool has no sub level. Job B treats NULL as half the card level. |
| `start_job` | Creation job, 1-6. 0 means not chosen. A re-run does not roll it again. |
| `start_zone` | 230 Southern San d'Oria, 235 Bastok Markets, 241 Windurst Woods, from `chars.nation` (pool nation if there is no character yet). |

`job`, `level`, `subjob`, `key_bot`, `race`, `name`, `charid`, and `accid` are not updated by the reset.

`freshStartJob` (`bot_pool.cpp:89-124`) and the SQL `CASE` (`fresh-start-reset.sql:157-165`) match:

- Jobs 1-6 stay that job.
- PLD, NIN, RUN start WAR.
- DRK, BST, SAM, DRG, BLU, PUP start WAR, except a Galka (race 8) starts MNK.
- BRD, COR, SCH, GEO start RDM.
- RNG, DNC start THF.
- SMN starts BLM.

Worked card: DRK starts MNK for a Galka and WAR for anyone else.

## Reset SQL

`/home/cocien/src/server-key-bots/modules/bots/fresh-start-reset.sql`

Header (`:1-24`) has the `mysqldump` of `xidb` to run first, with the map stopped.

dbtool imports every `modules/bots/*.sql`. `@fs_apply` defaults to 0 (`:27`, `:44-46`), so that import only creates the procedure, selects a skip message, and drops the procedure. Nothing is altered and nobody is wiped. To apply, in one session, with the map stopped:

```sql
SET @fs_apply := 1;
SET @fs_citizens := 0; -- bots.CITIZENS from settings/bots.lua
SOURCE /absolute/path/fresh-start-reset.sql;
```

`@fs_citizens` is the same rule as `citizenIds()`: the N lowest `charid`s among `enabled = 1` rows (`:123-132`). Disabled rows are not citizens and are reset. Keystone and JP are reset unless they are inside that lowest-id set. N = 0 resets every bot character.

A second apply wipes progress made after go-live. It does not replace `bot_fs_backup_*` (`CREATE TABLE IF NOT EXISTS`, `:56-119`) and does not overwrite a card or a `start_job` that is already set (`:144-172`).

The backup is taken after the column add and before any row change, so the character rows in it are the pre-reset copy. `bot_pool.job`, `level`, and `subjob` in that copy are the card. The new card columns are still 0 there. The backup includes citizens as well as everyone else.

DML is one transaction (`:141`, `:321`). A statement error rolls it back. The backup tables are DDL and already committed, which is why a failed apply can be re-run without destroying the pre-reset copy.

### Who is written

`bot_fs_reset` (`:134-139`) is every `bot_pool.charid <> 0` that is not a citizen. Character tables are limited to that set. Card and start columns are also filled for a non-citizen with `charid` 0 (no character yet). Citizens are not in any `UPDATE`.

### `bot_pool`

- `:144-152` card copy where `card_job = 0`.
- `:154-172` `start_job` and `start_zone` where `start_job = 0`.
- `:304-307` coordinates set to 0 when `zone` is not already `start_zone`.
- `:309-319` `zone` becomes `start_zone`. `diary` and `last_seen` cleared. `owner_port`, `handoff_zone`, `handoff_at`, `handoff_from` set to 0. `play_style` left as it is, or set once to 0, 1, or 2 (casual, regular, hardcore) when NULL.

Not modified: `job`, `level`, `subjob`, `key_bot`, `enabled`, `name`, `charid`, `accid`, `race`, `face`, `size`, `nation`, `personality`, `chattiness`.

### Character tables, reset charids only

| Table | Lines | What happens |
| --- | --- | --- |
| `char_jobs` | 174-175 | Deleted and inserted as the schema default: `unlocked` 126, `genkai` 50, WAR-THF at 1, advanced jobs at 0. |
| `char_exp` | 178-179 | Deleted and inserted as a new row: mode 0, every job exp 0, merits 0, limit points 0. |
| `char_stats` | 181-200 | `mjob` = `start_job`, `mlvl` 1, `sjob` 0, `slvl` 1, `title` 0, hp/mp 50, bazaar cleared, death, 2h, zoning, and pet columns 0. |
| `char_profile` | 202-223 | Rank points 0, all three ranks 1, all fame 0 including Norg, Abyssea, Adoulin, and `unity_leader` 0. |
| `char_storage` | 225-240 | Inventory 30, safe 50, locker/satchel/sack 0, case and wardrobes 80. |
| `char_unlocks` | 242-243 | Deleted and inserted as a fresh row: counters 0, homepoint and survival blobs NULL. |
| `char_history` | 245-246 | Deleted and inserted as a fresh row of zeros. |
| `char_pet` | 248-249 | Deleted and inserted as a blank row, the shape the character insert trigger makes. |
| `char_skills` | 251 | Deleted. No skill rows. |
| `char_spells` | 252 | Deleted. |
| `char_merit` | 253 | Deleted. |
| `char_job_points` | 254 | Deleted. |
| `char_effects` | 255 | Deleted. |
| `char_recast` | 256 | Deleted. |
| `char_monstrosity` | 257 | Deleted. |
| `char_style` | 258 | Deleted. |
| `char_fishing_contest_history` | 259 | Deleted. |
| `char_equip_saved` | 260 | Deleted. |
| `char_equip` | 261 | Deleted, so login does not equip slots whose items were removed. |
| `char_vars` | 262 | Deleted. `charCreate` writes the intro vars on first login. |
| `char_inventory` | 265-266 | Every item row deleted, then one empty row (slot 0, gil quantity 0). First login sets `START_GIL` when gil is lower. Linkshell pearls go away here. `linkshells` rows stay, and `linkshellUpkeep` re-issues a pearl. |
| `chars` | 270-298 | Position and home set to `start_zone`. Pool coordinates are kept only when `bot_pool.zone` is already that city; otherwise 0,0,0 and the login moves an origin point onto a real spot. `pos_prevzone` 0, `moghouse` 0, `boundary` 0, `playtime` 0. `missions`, `assault`, `campaign`, `eminence`, `quests`, `keyitems`, `set_blue_spells`, `abilities`, `weaponskills`, `titles` set NULL so New Adventurer is absent and `charCreate` runs. |
| `accounts_parties` | 300 | Deleted for these charids, before the session rows. |
| `accounts_sessions` | 301 | Deleted for these charids. |

Not deleted and not updated: `chars` identity (`charid`, `accid`, `charname`, `nation`), `char_look`, `accounts`, `linkshells`, `char_points`, `char_flags`, `char_chocobos`, `char_blacklist`, `auction_house`, `delivery_box`, `fishing_contest_entries`. Those last seven are in the backup only. Conquest points and auction listings therefore survive the wipe.

## Dry run

`/home/cocien/src/server-key-bots/modules/bots/check-fresh-start.sql`

Read-only of game tables. It lists citizens, then one row per non-citizen with the card and start job the reset would store, plus live `mjob`, `mlvl`, `genkai`, inventory size, gil, and playtime. Before the card columns exist, every row is a first fill. After they exist, a stored card or `start_job` is marked `keep`. It also counts backup tables. Set `@fs_citizens` first if `bots.CITIZENS` is not 0.

## Not built here

- `SHOP_GIL_RESERVE` forced to 0. Job J, on `bots.SMALL_PURSE`.
- Spell scrolls and `NATURAL_MAGIC`. Job C. This job only stops the direct grants.
- Goal planner. Job B. It can read `card_job`, `card_level`, `card_subjob`, `card_sublevel`.
- Citizen travel. Left out of the reset so they keep level and role.
- Starter-zone crowd and unattended camps. Server-side mob changes, not this module.
- `MAX_LEVEL`. The card is stored at 75 or below. Catch-up's own cap is already 75 and catch-up is forced off.
