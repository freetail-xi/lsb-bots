# Job BL notes

Blue magic stays the server's roll. `blueutils::TryLearningSpells` (`server-grokbuild` `src/map/utils/blueutils.cpp:84-184`, called from `src/map/entities/mob_entity.cpp:880` when the mob did not call for help, `:878`) already runs for a bot, because a bot is a character. No `SERVER_PATCH.diff`. The bot does not grant the spell.

On a kill, if the mob used a skill that maps to a blue spell (`GetSpellByMonsterSkillId`):

- The learner's main job is Blue Mage, in the killer's party or alliance (or the killer, if unpartied), same zone, within 100 yalms, and alive (`blueutils.cpp:112-152`).
- The spell is not already known (`:157`).
- Blue magic skill is at least the spell's skill cap minus 29. The cap is `GetMaxSkill(BlueMagic, BLU, spell's BLU level)` (`:162-168`).
- The chance is 33 plus the `BLUE_LEARN_CHANCE` mod (`:170`). One spell is attempted per kill (`:180`).

Set points and slots are `GetTotalBlueMagicPoints` / `GetTotalSlots` (`blueutils.cpp:286-338`): 6 slots and 10 points at level 1, then +2 slots and +5 points each 10 levels. A spell sets only if its BLU level is at most the mage's level and the points fit (`HasEnoughSetPoints`, `:186`).

## What the bot does

`BLUE_LEARN` defaults true and does nothing unless `NATURAL_MAGIC` is on (`bots.h:1018-1023`). `FRESH_START` forces `NATURAL_MAGIC`, so it hunts too. `settings/bots.lua` was not edited. The example key is `settings/bots.lua.example:53-56`.

With the switch off, prepare still logs `bots: <name> blue magic waits on a mob` and sets nothing (`bot_gear.cpp:2106-2111`). With both switches off, prepare still grants spells and calls `setBlueMagic` (`bot_gear.cpp:2094-2097`).

The plan is `kBluePlan` (`bots.h:1041-1061`): a cure (Pollen, then Healing Breeze, Wild Carrot, Magic Fruit), a damage spell, then a buff, then the lowest spell still missing. A row is wanted only when the mage does not know it, the spell's BLU level is at most the mage's level, the skill window above passes, and a loaded mob that uses it is in the kill window (`bot_ai.cpp:5977-6041`, `blueCanLearn` just above `blueBestDen`).

The kill window is `soloGaps` (BLU is -1 to +2). Under level 10 the den stays in a starting area when one exists. A zone another party is camping is skipped when a free zone exists (`bot_ai.cpp:5877-5968`). The den list is built from loaded field mobs, the same way the farm index is, and a build that found dens is reused until the zone count changes (`bot_ai.cpp` `blueIndex`). A build that found none is not kept; it tries again after the mission check. A tick does not walk zones except that retry. A Blue Mage's tick is a time check; every 5 seconds it reads the known-spell bits (`bot_ai.cpp:6063-6107`).

Solo, the next free-activity pick is that hunt (`bot_ai.cpp:6909-6913`). It walks there and fights that family until the spell is known or `FARM_MINUTES` (30 when unset) runs out (`bot_ai.cpp:6139-6238`, `6241-6273`). A hunt that stops for any reason other than learning the spell waits 15 minutes before another (`stopActivity`), so a failing one does not start again on the next tick and the other activities can run. With `ACTIVITIES` off, the same hunt runs from `pursueBlue` (`bot_ai.cpp:6277-6314`, called at `:14154`), unless a fish, craft, gather, or shop trip is already set.

A Blue Mage in a party does not start that hunt (`startBlue` returns when `PParty` is set, `bot_ai.cpp:6243`). Every 30 seconds it only looks at the party's current camp (`bot_ai.cpp:6117-6136`). If that camp's mobs use the spell, it logs the want and keeps fighting with the party. It does not change the camp.

The first look records spells already known and does not log them. A spell that appears after that logs the learn line (`bot_ai.cpp:6092-6104`).

Setting is learned spells only, plan order first, then any other learned blue spell that fits, inside the slot and point caps (`bot_gear.cpp:1618-1750`). It runs again when the main level changes or a spell was just learned, and not while engaged, in a cutscene, or zoning (`bot_ai.cpp:6109-6115`, and prepare at `bot_gear.cpp:2099-2103`). An unchanged set does not log.

## Log lines

- `bots: <name> wants blue <spell> (from <family> in <zone>)` — `bot_ai.cpp:6059`. Family is the mob family name (`Bee`, `Rabbit`). Zone is the camp zone text.
- `bots: <name> learns blue <spell>` — `bot_ai.cpp:6103`.
- `bots: <name> sets blue <n> spells (<points>/<max>)` — `bot_gear.cpp:1750`.
- The hunt also uses the ordinary activity line, `bots: <name> takes up solo (blue <spell>) at <zone>`.

## Test alone

One Blue Mage, main job BLU, level 1 to 5, no blue spells in `char_spells`, not a citizen, not in a party. `NATURAL_MAGIC` on (or `FRESH_START`, which forces it). Leave `BLUE_LEARN` unset or true. `PLAYER_ITEMS` off so a gear trip does not take the first idle stretch. `BOT_PARTIES` off, or leave the bot under `SOLO_BELOW` (10), so it is not recruited. `ACTIVITIES` on. The bot in a starter zone (West Ronfaure, South Gustaberg, or East Sarutabaruta) so the bees are loaded.

The first activity pick waits up to three minutes (`nameHash % 180`), then logs the want. Pollen is the level-1 cure; the family is Bee. The bot walks to that camp and fights bees. The learn line is the server's 33% roll, and only if the bee used Pollen before it died. One try per kill. The set line follows once that fight has ended (`sets blue 1 spells (1/10)` at level 1). A timeout ends the hunt after `FARM_MINUTES` and waits 15 minutes before the next one.

`JOB_BL_TEST.json` watches those three lines. The learn and the set need a real kill, so their timeouts are long.

## Review fixes

- `bot_ai.cpp` `pursueBlue` / `startBlue`: fixed. A fish, craft, gather, or shop trip returns before a blue hunt starts, so that trip keeps its state and keeps moving.
- `bot_ai.cpp` `stopActivity`: fixed. A blue hunt that stops for any reason other than `learned` sets `blueRest` for 15 minutes, so a failing hunt does not start again on the same tick.
- `bot_gear.cpp` `prepare`: fixed. The set is rebuilt only when the bot is calm (normal status, not in an event, not zoning, not engaged). Otherwise the level and dirty flags stay, and `noteBlue` equips once the fight is over.
- `bot_gear.cpp` `equipLearnedBlue` and `setBlueMagic`: fixed. After spells are set, the client gets the command, extended-job, and status packets, `UpdateHealth` runs, and each set spell takes a 60s magic recast, as the player's set packet does.
- `bot_ai.cpp` `blueIndex`: fixed. An empty den index is not marked ready, and it is rebuilt after the mission check instead of staying empty for the process.
- `bot_ai.cpp` den names: fixed. A den keeps every distinct packet and script name in its level band, so a party camp that names a later template still matches.
- `bot_ai.cpp` `blueNameListed`: fixed. A suffixed camp token matches only when the packet and script names are the same, as `matchesToken` does.
