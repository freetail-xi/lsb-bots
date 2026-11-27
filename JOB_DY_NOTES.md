# Job DY notes

Classic Dynamis only (zones 39–42, 134–135, 185–188). Divergence is not included. `settings/bots.lua` was not edited. This tree was not compiled.

## What changed

`settings/bots.lua.example` line 127, after `SEA`:

`DYNAMIS = false` — enter classic Dynamis with that alliance through the Trail Markings, after a real player is already inside. `false` waits outside. Read with `settingOr` (`bots.h` `dynamisOn`, lines 85–89). The switch needs `ALLIANCE` and does not depend on `SKY` or `SEA`.

`bots.h`

- `dynamisZone` (lines 92–110): Valkurm 39, Buburimu 40, Qufim 41, Tavnazia 42, Beaucedine 134, Xarcabard 135, San d'Oria 185, Bastok 186, Windurst 187, Jeuno 188.
- `Bot::eventHold` comment now covers Dynamis (line 474).
- `dynamisEntered`, `dynamisNoGlass`, `dynamisLeft` (lines 478–480).

`bot_ai.cpp`

- `eventZoneOn` (line 147) is Sky when `SKY` is on, Sea when `SEA` is on, or classic Dynamis when `DYNAMIS` is on. `eventZone` (line 152) includes Dynamis even when the switch is off, so `refuseEvent` can wait outside.
- `extensionMob` (lines 172–201): time-extension and mega-boss names. See below.
- Census counters `gDynaEnters`, `gDynaEngages`, `gDynaWaits`, `gDynaLeaves` (lines 3446–3449). `countEvent` (lines 3451–3459) takes the Dynamis bucket. The line (3494) is `bots: events: sky follows N engages N waits N; sea follows N engages N waits N; dynamis enters N engages N waits N leaves N`. All four Dynamis counters reset with the Sky and Sea ones, and they are zeroed when `ALLIANCE` is off.
- `dynamisBit` (lines 4425–4453) and `AllianceLook::dynamisReal` / `dynamisWith` (lines 4466–4467). The existing alliance walk sets the bit when a real member is standing in that Dynamis zone (lines 4538–4546). No new zone scan.
- `refuseEvent` (lines 4617–4681). A Dynamis destination with a real ally in the alliance always returns true (lines 4639–4656). Travel is never the entry. Switch off: one log, `bots: <name> waits outside <zone> (DYNAMIS off)`, and `gDynaWaits`. Switch on: path cleared, no off-log; `approachDynamis` does the markings. An all-bot alliance (`!look.player`) is not held, same as Sky and Sea. `ALLIANCE` off returns before that and allows the zone change.
- `noteEventFollow` (lines 4684–4703) returns before a Dynamis destination, so it does not log "follows into" or count an enter.
- Trail Markings table `kDynaGates` (lines 4812–4822), `dynaMenu` (4842–4878), `approachDynamis` (4883–4947), `followOrDynamis` (4950–4960). The two alliance follows at the end of `think` call `followOrDynamis` (lines 7504 and 7509). Camp and return follows stay on `follow`, which still hits `refuseEvent`.
- `finishEvent` still sends `EndPara` 0 (line 282). That is the enter option, and it is also what cutscene 100 ejects on. The in-event path (around line 6491) finishes any non-battlefield event with that packet, including cutscene 100.
- Enter log (lines 6969–6988): once per visit, when the bot is in a classic Dynamis zone and has status 800. Cleared when it is not in one of those zones.
- `keepNoted` includes Dynamis while the switch is on (line 6994), so the noted mob is not dropped inside.
- Yield (computed line 7018, acted on lines 7312–7329): under 25% HP, disengage, follow the guide, log once per mob id.
- A `???` / `qm` trade in a Dynamis zone stops with "a dynamis pop" (line 2540). Sea still says "a ??? trade". Sky still says "a god spawn".
- Homepoint in a zone whose switch is on sets `eventHold` (lines 6456–6458). `approachDynamis` returns while that hold is set (line 4895). `follow` still clears the hold once the follow target shares the bot's zone.

`bot_combat.cpp`

- `dynamisFight` / `dynamisMob` (lines 180–188).
- `tryCast` (line 196): no spell with `TARGET_ENEMY` on a mob.
- `tryAbility` (line 238): no ability whose target is a mob.
- `tryWeaponSkill` (line 565): no weaponskill at all while `DYNAMIS` is on and the bot is in a classic Dynamis zone.

## Entry flow

Server, `scripts/globals/dynamis.lua`:

- `entryNpcOnTrigger` (311–376). The menu opens only with the Prismatic Hourglass (key item 1550), main level at least `main.DYNA_LEVEL_MIN` (default 65, `settings/default/main.lua` 221), and `(dynaWaitxDay + BETWEEN_2DYNA_WAIT_TIME * 3600) < GetSystemTime()` (367). A stamp of 0 passes that test. `DYNA_MIDNIGHT_RESET` changes the stamp `handleEntryTime` writes (291–305), not the comparison. Zone requirements are the `reqs` functions in `entryInfo` (29–160): Beaucedine the four Hydra Corps key items (scepter 486, eyeglass 487, lantern 488, tactical map 489); Xarcabard the insignia (490); Valkurm, Buburimu, and Qufim `hasCompletedMission(CoP, DARKNESS_NAMED)` or `FREE_COP_DYNAMIS == 1`. Darkness Named is mission 358 (`scripts/globals/missions.lua` 222). Completion is `358 < m_missionLog[CoP].current` (`src/map/lua/lua_base_entity.cpp` 8696). Tavnazia requires the Buburimu, Qufim, and Valkurm slivers (740, 741, 739).
- `entryNpcOnEventFinish` (378–410). Because `and` binds tighter than `or`, `(csid == csMenu and (option == 0 or option == 1)) or csid == csFirst` enters. Option 0 enters without the subjob restriction. Option 1 also enters and the zone-in adds `SJ_RESTRICTION` when `Dynamis_subjob == 1` (458–461). The bot sends option 0. Finishing `csFirst` with any option also enters. The same finish sets `Dynamis_Entry` to 1 and calls `setPos` to `enterPos`.
- `zoneOnZoneIn` (451–483). `Dynamis_Entry == 1` (or a GM) adds status `dynamis` (id 800) for 3600 seconds and clears the flag (458–469). No status starts cutscene 100 (472–473).
- `zoneOnEventFinish` (485–492). Cutscene 100 `setPos` to `ejectPos`. The option is ignored. The existing finish path already ends that cutscene with option 0, so an accidental entry is ejected without a new packet.

The bot side:

1. `followOrDynamis` calls `approachDynamis` only when `DYNAMIS` is on, the guide is in a classic Dynamis zone, and that zone is not the bot's zone.
2. `eventHold` (a homepoint from a zone whose switch is on) stops it.
3. A real alliance member must already be in that same Dynamis zone (`dynamisReal` bit from the alliance walk). Otherwise the path is cleared and the bot does not walk up.
4. No Prismatic Hourglass: path cleared, one log `bots: <name> waits outside Dynamis (no hourglass)`, `gDynaWaits`. It does not talk and it does not `travel` into the zone.
5. Otherwise `travel` to the entry zone (a normal zone, so `refuseEvent` allows it) and `walkTo` the markings. Within 4 yalms, `dynaMenu` must pass or it does not talk.
6. `dynaMenu` also refuses the city shrouded-sand cutscene: `Dynamis_Status` bit 0 set, the gate has `csVial`, and the bot does not hold the Vial of Shrouded Sand (492). Finishing that cutscene grants the vial (`dynamis.lua` 382–386). This job does not grant key items, so the bot stands at the markings until the bit is clear or it already holds the vial.
7. The victory cutscene (`beatVar == 1`, lines 355–359 and 387–389) is not the menu. Talking is allowed. Option 0 only clears the var. The enter log is not written for that. The next talk can open the menu.
8. Tavnazia's first trigger (`csBit == 10`, requirements met, bit not set, lines 319–328) starts `csFirst` without the hourglass check, and finishing `csFirst` enters. The bot will not talk without the hourglass, and `dynaMenu` also requires the level and the wait, so it does not use that quirk to skip the lockout.
9. Talk is `zoneutils::GetEntity(id, TYPE_NPC)` (`src/map/utils/zoneutils.cpp` 542–551), throttled about 5 seconds. No `ForEachNpc`. The ids decode to the yaml rows: Southern San d'Oria 17719536 at (137.208, -2.121, 122.202), Bastok Mines 17735798, Windurst Walls 17756306, Ru'Lude Gardens 17772629, Beaucedine 17232242, Xarcabard 17236333, Valkurm Hieroglyphics 17199743, Buburimu 17261191, Qufim 17293763, Tavnazian Safehold 16883868 (no rotation in the yaml; the bot uses 0). Dreamland entry NPCs are named Hieroglyphics and call the same entry function. Menu and first-cutscene ids are the `csMenu` / `csFirst` values in `entryInfo`.
10. The enter log is written when the bot is inside and has the Dynamis status, once per visit: `bots: <name> enters <zone> with <player>`. `<zone>` is `campZoneText`, which runs the zone name through `pretty` (`bot_combat.cpp` 374–408): `Dynamis-San_dOria` becomes `Dynamis-San d'Oria`. `<player>` is a real member already in that zone, or else the alliance's real member. The flag clears on leaving the Dynamis zone, so a homepoint back to the same city does not swallow the next entry.

## Raid-leader rule

Each character enters on their own hourglass, so a bot never starts a run.

- It does not enter until a real alliance member is already in that Dynamis zone.
- `travel` into a Dynamis zone is refused whenever a real ally is in the alliance, switch on or off.
- A `???` / `qm` trade in Dynamis is refused for every bot, including one that leads the alliance. That covers the pop items in these zones.
- Nothing in this job promotes a bot to alliance leader. A bot that already leads the main party, and is the alliance leader, has no follow target (`think` only points a party leader at `company.mainLeader` when that leader is someone else, lines 6960–6963). It does not walk to the markings and it does not open them.
- Party leaders follow the main-party leader, who is the real player when one is in the alliance. Members follow their party leader and use the markings only after that guide is inside, which is after the real player.

## No procs

`scripts/mixins/dynamis_beastmen.lua` 48–75: `MAGIC_TAKE` 8%, `WEAPONSKILL_TAKE` 25%, `ABILITY_TAKE` 20%, on the mob.

Gated in the existing choice functions, and only while `dynamisOn()` is true:

- `tryCast` returns false when the target is a mob and the spell's valid targets include `TARGET_ENEMY`. Cures, haste, protect, and party songs do not have that bit, so they still go out.
- `tryAbility` returns false when the target is a mob. Provoke, bash, jump, mug, blood pacts, Fight, and Assault stop. A self buff and a curing waltz target a player, so they still go out.
- `tryWeaponSkill` returns false for the whole function. A weaponskill is always on the fight target.

Shoot is not a job ability, weaponskill, or spell, and it is not one of those three listeners. It is unchanged. A pet that is already out can still melee on its own. Call Beast and Call Wyvern target the bot, so those summons still go out. Fight, Assault, and blood pacts do not.

The gates are off when `DYNAMIS` is off, including a bot already standing inside. Same shape as the Sea reviewer change for Absolute Virtue: turning the key off does not change combat.

## No time extension

`timeExtensionOnDeath` (`dynamis.lua` 531–577) gives the key item and the extra minutes to the `player` argument of that death when that player has the Dynamis status and does not already hold the key item. `optParams.isKiller` (580) only picks the next spawn in the group. `megaBossOnDeath` (519–529) gives the title and the win key item to that same `player`. The mob's `onMobDeath` passes the killer as `player`.

The names are the mob scripts that call those two functions, matched on `getName()` and `packetName` after lowercasing, turning spaces and hyphens into underscores, and dropping quotes. So `Gu'Dha Effigy` and `Overlord's Tombstone` match.

Time extension: Prototype Eye, Statue Prototype, Tombstone Prototype, Effigy Prototype, Icon Prototype, Avatar Idol, Warchief Tombstone, Adamantking Image, Goblin Statue, Rearguard Eye.

Mega boss: Dynamis Lord, Tzee Xicu Idol, Cirrate Christelle, Diabolos Club / Diamond / Heart / Spade, Overlord's Tombstone, Antaeus, Goblin Golem, Apocalyptic Beast, Angra Mainyu, Gu'Dha Effigy.

The zone `IDs.lua` `TIME_EXTENSION` tables are the authoritative mob ids, and one mob per group is spawned (`zoneOnInitialize` 412–432). A name match can include a mob that shares the script but is not in the table. `timeExtensionOnDeath` then prints and does not extend (589–593), so backing off is still safe. Refill statues (Serjeant Tombstone, Adamantking Effigy, Avatar Icon, Goblin Replica) are not these names and are not yielded. No `Arch_*` script calls `megaBossOnDeath`. Diabolos Somnus, Nox, Umbra, and Letum do not call it either (`Dynamis-Tavnazia/IDs.lua` lists them as a separate pop). Pets of a time-extension mob are not yielded.

While `DYNAMIS` is on, the bot's current target is the only HP check. Under 25% it sends Attack Off, follows the guide, and logs once: `bots: <name> leaves <mob> for <player> (time extension)`.

Could not confirm: a display name that matches neither `getName()` nor `packetName` (both are checked); whether a party member on another map process is present in this process's alliance list (if they are not, the bot will not see them inside and will not enter); client-side movement during a cutscene, same limit as Job SE.

## Loot

`canSellItem` (`bot_eg.cpp` 45–48) rejects `ITEM_CURRENCY`. `wantsDrop` (`bot_ai.cpp` 5263–5283) falls through to `canSellId`, so `LOOT_AFTER_PASS` does not lot Dynamis currency. `passLoot` still sends 0x042 for a drop it does not want. Classic Dynamis uses the party or alliance treasure pool that `passLoot` already reads.

A bot that was told to want that item id, is farming it, owns it as a craft material, or has a live craft-supply plan for it would still lot it. Nothing in these flows tells a bot to want a Dynamis coin.

## Key off

| ALLIANCE | SKY | SEA | DYNAMIS | What a bot does |
| --- | --- | --- | --- | --- |
| off | any | any | any | `eventZoneOn` is false. `lookAlliance` returns empty. Invites are unchanged. `refuseEvent` allows the zone change. |
| on | off | off | off | Waits outside Sky, Sea, and Dynamis while a real player is in the alliance. One log per zone: `(SKY off)`, `(SEA off)`, `(DYNAMIS off)`. |
| on | on | off | off | Follows into Sky. Waits outside Sea and Dynamis. |
| on | off | on | off | Follows into Sea. Waits outside Sky and Dynamis. |
| on | off | off | on | Walks to the markings after a real player is inside. Waits outside Sky and Sea. Does not `travel` into Dynamis. |
| on | on | on | on | Each family uses its own path. Dynamis stays the markings. |

Turning a switch off does not teleport a bot that is already inside. The Dynamis proc gates and the 25% backoff also turn off, because they require `dynamisOn()`.

`eventHold` is set only when the bot homepoints in a zone whose own switch is on. It blocks a later trip into a family whose switch is on until the follow target is in the bot's zone. A family whose switch is off still uses the wait-outside log instead of that hold. `DYNAMIS` on never makes `travel` the way in.

An all-bot alliance is not held, same as Sky and Sea. With a real ally present, Dynamis travel is refused even when the switch is on.

## Open owner question

How a bot obtains a Prismatic Hourglass is out of scope. Buying from Haggleblix, Antiquix, or Lootblox was not added. The M1RV test is a GM giving the key item. The same question covers the Hydra Corps key items, the three slivers, and a CoP mission the menu requires: the bot will not talk until those checks pass, and this job does not grant them.

## M1RV

`DYNAMIS` and `ALLIANCE` both on unless a step says otherwise. A real player in the bot's alliance. Do not compile this tree here; the manager compiles.

No hourglass:

- Player enters a classic Dynamis zone. The bot logs `bots: <name> waits outside Dynamis (no hourglass)` once and does not talk to the Trail Markings or Hieroglyphics.
- A GM warp that lands the bot inside without the Dynamis status plays cutscene 100. The bot finishes it. The server ejects it to that zone's `ejectPos`.
- `DYNAMIS` off, `ALLIANCE` on: the bot logs `bots: <name> waits outside Dynamis-<zone> (DYNAMIS off)` and does not zone in. A bot already inside is not moved.

With the hourglass (a GM gives it), and the level, wait, and zone key items the menu wants:

- The bot does not zone in before the player is inside. After the player is inside it walks to that zone's markings, talks, and the log is `bots: <name> enters Dynamis-<zone> with <player>`.
- Inside it cures and buffs the alliance. It does not weaponskill, does not use a job ability on a mob, and does not nuke.
- It melees only a mob a real member has claimed. On a time-extension or mega-boss mob under 25% HP it disengages and logs `bots: <name> leaves <mob> for <player> (time extension)`.
- It passes Dynamis currency (0x042). It does not lot the coins.
- After a death it waits out the existing raise, then homepoints, and does not re-enter until the follow target is back in its zone.
- Census line includes `dynamis enters`, `engages`, `waits`, and `leaves`.
