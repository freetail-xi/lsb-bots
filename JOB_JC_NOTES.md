# Job J notes

Bots can leave their home job, level a support job and up to two other jobs, and switch to a job a recruiting party is missing. `JOB_CHANGE = false` keeps today's behaviour: one job, and a subjob whose level is copied from the main.

No new table and no new column. The plan is rebuilt from the name, race and home job. The wait between changes is the character's play time, stored in the existing charvar `bot-job-play`.

## What changed

- `bots.h:72` `JobPlan`. `bots.h:217` remembers whether this login and this stay in town have already been considered, and whether gear must be built again.
- `settings/bots.lua.example:31` `JOB_CHANGE`, `JOB_CHANGE_MINUTES` (120), `JOB_LEVEL_SUB_CHANCE` (30), `JOB_LEVEL_EXTRA_CHANCE` (15), `JOB_NEVER_CHANGE_SHARE` (25). A missing `JOB_CHANGE` reads as false.
- `bot_gear.cpp:509` the support table and the extra-job weights, in one place. Race doubles a favoured job's weight and, three times in four, picks a favoured support. About one bot in five who does change has two extras. `JOB_NEVER_CHANGE_SHARE` is the percent who have none and never leave the home job. A `bot_pool.subjob` value, when set, replaces the table (`bot_gear.cpp:694` `ensurePlan`).
- `bot_gear.cpp:484` with `JOB_CHANGE` on, prepare no longer runs the old subjob script (the one that sets the sub level equal to the main).
- `bot_gear.cpp:886` `mirrorJobChange` does the mog-house job change. `bot_gear.cpp:1232` `takeJob` unlocks the job, sets a new job to level 1, calls that, logs, and marks play time. `bot_gear.cpp:1277` `partyJob` is the job a free bot already has that fills a missing role inside the band. `bot_gear.cpp:1322` `reviewJob` is the login or town-stop roll.
- `bot_module.cpp:277` the recruit pick, after tank, healer and support have nobody, asks a bot in town to change before it is invited. `bot_module.cpp:791` runs the login and town-stop roll, then `prepare` even when the level did not change, and sends a job under `SOLO_BELOW` to a starting area (`bot_module.cpp:813`).
- `bot_pool.cpp:240` while `JOB_CHANGE` is on, the pool's job column stays the home job and the level used for placement is `char_stats.mlvl` (the job they are on), not the higher of that and the home level.
- `bot_chat.cpp:838` and `bot_brain.cpp:634` add one clause, `also WHM 34, NIN 18`, for other jobs already at level 1 or more. The rest of the prompt is unchanged.

A bot may change only in a city, a mog house, or a zone with the mog menu; not in a party, an event, or a fight; not while gathering or as a citizen; and at most once per `JOB_CHANGE_MINUTES` of play (`bot_gear.cpp:762`). A login outside a town is not a roll. The next time they are standing still in town is. One roll per stay.

Reasons in the log: `sub` (level the support job, or set it as the sub), `extra`, `home` (back to the home job once the support job is at least half), `party`.

```
bots: Name changes job WAR40/NIN18 -> WHM30/NIN1 (party)
```

The number after the sub is the level stored on `char_jobs`, not the capped sub level the client shows (half the main, from `map.SUBJOB_RATIO`).

Bots in the never-change share still take the support job as a sub once the home job is 18. They do not level it as a main, do not play an extra, and do not switch for a party.

## Server path mirrored

`GP_CLI_COMMAND_MYROOM_JOB::process` in `..\freetail-server\src\map\packets\c2s\0x100_myroom_job.cpp:73-210`.

That is the client packet for a job change in the mog house. `validate` is at lines 50-71 (in an event, monstrosity, not in a mog house or a mog-menu zone, job locked, or MON). The bot code does not send the packet. It calls the same functions, in the same order:

save the current gear (`charutils::SaveJobChangeGear`), and when the main job changes: `resetPetZoningInfo`, `RemoveAllEquipment`, `SetMJob`, swap the sub if it would match the new main, `SetMLevel` / `SetSLevel` from `jobs.job`, `puppetutils::LoadAutomaton`, clear merit mode when the new job is under 75 or Limit Breaker is missing. When the sub changes and is not the main: `SetSJob`, `SetSLevel`, `LoadAutomaton`, unequip a weapon in the sub slot. Then blue spells (`blueutils::LoadSetSpells` / `ValidateBlueSpells` / `UnequipAllBlueSpells`), `SetStyleLock(false)`, `luautils::CheckForGearSet`, `jobpointutils::RefreshGiftMods`, `BuildingCharSkillsTable`, `CalculateStats`, `BuildingCharTraitsTable`, `PRecastContainer->ChangeJob`, `BuildingCharAbilityTable`, `BuildingCharWeaponSkills`, `LoadJobChangeGear` when the main changed, cancel a teleport, drop job-change status effects, interrupt a spell or item, `ForParty` latent check, full HP and MP, `UPDATE_HP`, `SaveCharStats` (`charutils.cpp:5752`, which writes `char_stats.mjob` and `char_stats.sjob`), then the same job, status, recast, command, extended-job, merit, monstrosity and `CCharSyncPacket` pushes as lines 199-209.

Two things the packet does not do, both required here:

- `charutils::SaveCharJob` (`charutils.cpp:5934`) before the switch, so a new job is unlocked and stored at level 1, and again after, for the main and the sub. The packet only changes which job is current; the level was already on `char_jobs`.
- After `LoadJobChangeGear`, `bot_gear.cpp` `prepare` puts the bot's own gear, spells and capped skills back on. A bot has no mog-house gear set worth keeping.

A live pet is despawned first. The packet does not. A player in the mog house does not have one out.

`CLuaBaseEntity::changeJob` (`lua_base_entity.cpp:7101`) and `changesJob` (`:7254`, which calls `charutils::UpdateSubJob` at `charutils.cpp:1749`) are the script shortcuts. They were not used. They skip the gear save and load, use `RemoveAllEquipMods` instead of `RemoveAllEquipment`, and `changeJob` also calls `CheckValidEquipment`, `SaveCharExp` and `monstrosity::HandleJobChange`, which the packet does not.

## Test plan (M1RV)

Copy the five keys into the live `settings/bots.lua`. Until `JOB_CHANGE` is present it stays off.

1. Restart the map. A bot in a city, not in a party, should log either nothing (already on the home job with the right sub, or the roll missed) or:

   `bots: <name> changes job <OLD><lvl>/<sub> -> <NEW><lvl>/<sub> (sub|extra|home)`

2. After a line, the current job is on `char_stats`, not `chars`. `chars` has no `mjob` or `sjob` column (`sql/chars.sql`). `SaveCharStats` writes `char_stats`.

   ```sql
   SELECT b.name, b.job AS home_job, s.mjob, s.sjob, s.mlvl, s.slvl,
          j.unlocked, j.war, j.whm, j.rdm, j.pld, j.brd, j.nin
   FROM bot_pool b
   JOIN char_stats s ON s.charid = b.charid
   JOIN char_jobs j ON j.charid = b.charid
   WHERE b.name = 'Name';
   ```

   `s.mjob` / `s.mlvl` match the new job in the log. `j.<job>` for a job they just started is 1. `chars.playtime` and the charvar move together:

   ```sql
   SELECT c.playtime, v.varname, v.value
   FROM chars c
   LEFT JOIN char_vars v ON v.charid = c.charid AND v.varname = 'bot-job-play'
   WHERE c.charid = ?;
   ```

3. A job under `SOLO_BELOW` logs `bots: <name> goes to <zone> to level (level N)` and they solo in a starting area, same as a new bot.

4. Force a party switch. Set `JOB_CHANGE_MINUTES = 0` and `JOB_NEVER_CHANGE_SHARE = 0`, and `CAMP_CHANCE = 0` so the next login is at the pool home. Use a bot whose home zone is a city (Southern San d'Oria is 230). While they are offline:

   ```sql
   -- WHM is job 3. The unlock bit is 1 << 3.
   UPDATE char_jobs
   SET whm = 30, unlocked = unlocked | 8
   WHERE charid = ?;
   ```

   Leave `char_stats.mjob` as something that is not a healer (WAR is 1). Restart, let a bot party recruit with a band that includes 30 and no healer, with this bot online, in the city, and not in a party. The log reason is `party`, and `char_stats.mjob` becomes 3 with `mlvl` 30. A bot who is not in a city is skipped for that slot.

   Job ids: WAR 1, MNK 2, WHM 3, BLM 4, RDM 5, THF 6, PLD 7, DRK 8, BST 9, BRD 10, RNG 11, SAM 12, NIN 13.

## Assumptions

Not checked in `..\freetail-server`, or only read far enough to call the same function:

- Which zones actually set `ZoneType::City` or `ZoneMisc::Mogmenu`. The gate treats a city, a mog house, or a mog-menu zone as a place a bot may change. `validate`'s zone check was not executed, because the packet is not sent.
- `PRecastContainer`, `PLatentEffectContainer`, `StatusEffectContainer` and `PAI` are present on a loaded character. The packet uses them the same way. A change never runs while the bot is in a party, so `ForParty` only touches the bot.
- `char_equip_saved` exists. `SaveJobChangeGear` inserts into it. The table was not opened.
- `blueutils` load, validate and unequip, `jobpointutils::RefreshGiftMods`, `puppetutils::LoadAutomaton` and the merit and monstrosity packets are safe for a bot who is not BLU, PUP or MON. They are the packet's calls. Their bodies were not read.
- A new job's exp stays 0. `addExp` was not read. `genkai` is one column on `char_jobs` and is already raised by the home job (`jobLevelQueries` in `bot_pool.cpp`). It was not re-checked.
- `map.SUBJOB_RATIO` on M1RV is the usual half. `SetSLevel` (`battle_entity.cpp` around 1819) applies whatever the setting is. The live value was not read.
- `setCharVar` and `SavePlayTime` (`charutils.cpp:6292`) persist before the next crash. The zone's own play-time save was not followed. If a logout drops play time gained after the change, the wait gets longer, not shorter.
- `DespawnPet` with no pet is skipped. Its behaviour with an avatar out was not read past the logout call this module already uses.
- `CLuaBaseEntity::changeJob` was read and not used. Its extra steps (`CheckValidEquipment`, `SaveCharExp`, `HandleJobChange`) were not compared line by line past `lua_base_entity.cpp:7101-7166`.
- Bots already given a sub by the old script have that sub's `char_jobs` level set equal to the main. Those numbers are left as they are. A support job that was filled that way is not under half, so it is not leveled again.
- The never-change share is applied to main-job changes only. Party need does not override it.
- `1 << job` matches `char_jobs.unlocked`, as `createCharacter` already writes it. The column width was not measured past that.

## Review (Claude, 2026-11-25)
- mirrorJobChange is a faithful copy of GP_CLI_COMMAND_MYROOM_JOB::process (0x100_myroom_job.cpp:73-210) plus SaveCharJob. Follow-up: send the real 0x100 packet through makePacket instead, so it can never drift from the server.
- This job's docs were first written over the old JOB_J.md / JOB_J_NOTES.md (Job J: wipe regroup); those were restored and this job renamed JC.
