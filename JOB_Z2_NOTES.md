# Job Z2 notes

Unpartied bots can fish and craft. Each is a trip like gathering: start, one step per think, a logged stop reason, then ten minutes of rest. The bot sends the client packets. It does not call `StartFishing` or `startSynth` itself.

## Build list

This module has no `CMakeLists.txt`. `..\freetail-server\cmake\project\Modules.cmake` (lines 12-20) compiles every `.cpp` in the module directory when that file is absent. A `CMakeLists.txt` here would turn the glob off and drop the rest of the module, so none was added. `bot_trade.cpp` is on the build by being a `.cpp` in this folder.

## What changed

- `bot_trade.cpp` (new). Loads fishing areas, rods, bait, fish, item `BaseSell`, and `synth_recipes` once. `loadTradeData` at line 1134. `startFishing` 1286, `onFishingTrip` 1336, `stopFishing` 1271. `startCrafting` 1468, `onCraftingTrip` 1551, `stopCrafting` 1453. `tradeKept` 1266 keeps rods, bait, and fish out of the bag purge.
- `bots.h`. `FishTrip` at line 189, `CraftTrip` at line 208. On `Bot`: `fishing`, `nextFish`, `crafting`, `nextCraft`, and `needItem` (the cheapest missing ingredient, item id, 0 when there is none) around line 291. Declarations at line 385.
- `bot_ai.cpp`. A party, or a pending invite, stops both trips with `party invite` (lines 2418 and 2438). Going idle stops them with `idle` (line 2624) so a line or a counted synth is not left up. A fight stops fishing with `attacked` (line 2743). Crafting is not stopped for aggro; that is not in its stop list. Ongoing trips run in the same unpartied branch as gathering (line 2910). A hunt look with nothing to fight tries gather, then fishing, then crafting, and only when `PParty` is null (line 2934).
- `bot_module.cpp` line 496. `loadTradeData()` after the pool is loaded, and only when bots are enabled.
- `bot_gear.cpp`. While a fishing trip is up, prepare does not touch ranged or ammo (line 534) and restock does not fill the ammo slot (line 617). Swapping gear does not delete a rod, bait, or fish (line 555). The bag purge skips a bot that is fishing or crafting, and never deletes those items (line 605).
- `settings/bots.lua.example` lines 33-34. `FISH_CHANCE = 10`, `CRAFT_CHANCE = 10`. Percent, same roll as `GATHER_CHANCE`. 0 is off. The running `settings/bots.lua` is not this file; the two keys have to be copied there or the setting read fails.

## Packets and server functions mirrored

Fishing, in order:

- Cast: `GP_CLI_COMMAND_ACTION` action `Fish` (`0x01a_action.h` line 64, handler `0x01a_action.cpp` line 413). Refused while in an event, healing, sitting, crafting, already fishing, prevented, or mounted (`0x01a_action.cpp` line 123). `fishingutils::StartFishing` (`fishingutils.cpp` line 2090) requires `map.FISHING_ENABLE`, `map.FISHING_MIN_LEVEL`, `nextFishTime` (last cast plus 5 earth seconds, line 2116), animation `None` (line 2152), a ranged weapon whose skill is Fishing (line 2165), and bait the same way (line 2174). It sets `hookDelay` from `GetHookTime` (line 352) and animation `NewFishingStart` (line 2188).
- Bite check: `GP_CLI_COMMAND_FISHING_2` (`0x110`) mode `RequestCheckHook` (2), `para` and `para2` both 0, `UniqueNo` and `ActIndex` the character (`0x110_fishing_2.cpp` lines 42-45). `0x066` is the same struct and is not sent. `FishingAction` (`fishingutils.cpp` line 2921) rejects a check earlier than `lastCastTime + hookDelay - 2` (line 2958). `vanadiel_timestamp` is earth seconds (`earth_time.h` line 327), and `hookDelay` is in those same seconds, so the bot waits the full `hookDelay` plus 1-3 seconds.
- Minigame end: mode `RequestEndMiniGame` (3). `para` 0-4 is a catch, then `ReelCheck` can still lose, snap, or break the rod (`fishingutils.cpp` line 3056). 5-20 is lost for low skill (line 3118). 21-100 is a line break (line 3134). 101-256 is give up; 200 is the force exit (line 3147). A non-zero `para2` must equal `hookedFish->special` (`0x110_fishing_2.cpp` line 56). The bot's chance is `clamp(50 + (GetFishingSkill - catchlevel) * 4, 8, 92)`. `GetFishingSkill` is `fishingutils.cpp` line 1218. Success sends `para` 0 and `para2` = special. A miss sends `para` 10 when skill+5 is under the fish, otherwise `para` 50. It never sends a perfect result every time. The wait is a fraction of `timelimit` (clamped to 4-40 seconds): about half to all of it on a success, and a shorter wait on a miss.
- Release: mode `RequestRelease` (4), `para` and `para2` 0 (`fishingutils.cpp` line 3198). Give up sends end with `para` 200, then release.

Where it stands: `GetFishingArea` (`fishingutils.cpp` line 1449) returns the first whole-zone row it reaches (line 1467), and only uses a cylinder or polygon that is inside and earlier in area-id order. The bot uses the same rule. Cylinder and polygon tests are `isInsideCylinder` (line 1419) and `isInsidePoly` (line 1386). The radius is stored as `uint8`, matching `LoadFishingAreas` (line 3285), which truncates the SQL `smallint`. Bounds are trimmed the same way (lines 3266-3272). A whole-zone row has no shore: the bot fishes where it stands, or at a `findCamps` spot if it had to zone. It does not walk to 0,0,0.

Crafting:

- `GP_CLI_COMMAND_COMBINE_ASK` (`0x096`). `Crystal`, `CrystalIdx`, `Items`, `ItemNo`, `TableNo` are the inventory slots. `HashNo` is not checked; it is sent as 0. The handler (`0x096_combine_ask.cpp` line 79) rejects a synth sooner than 15 seconds after `m_LastSynthTime` (line 92) and then calls `synthutils::startSynth` (line 152, function at `synthutils.cpp` line 1179).
- The result is decided inside `startSynth`. The player sees it when `sendSynthDone` runs (`synthutils.cpp` line 1230), which is when `CSynthState` finishes. That state lasts 16 seconds (`synth_state.h` line 48) and `CanChangeState` is false the whole time (`synth_state.cpp` line 102), so the bot's think does not run during it. The zone still ticks the character (`zone_entities.cpp` line 1946). The bot logs NQ, HQ (any of HQ1-HQ3), or break when the animation leaves `Synth`, and a skill-up if `RealSkills.skill` for that craft rose. Tenths: 12 is logged as `1.2`.
- Another synth waits 3-6 seconds after that, which is already past the 15 second gate.
- Skill to attempt a recipe is `currentSkill < skill*10 - 150` cancels (`synthutils.cpp` line 424), i.e. more than 15 under the cap. The band used here is the job's band: the recipe's main skill in `[bot skill, bot skill + 10]`. `doSynthSkillUp` (line 967) skills up on a smaller window when `map.CRAFT_MODERN_SYSTEM` is on (`baseDiff > -11`) and only when the recipe is over the skill in the era path (`baseDiff > 0`). The trip follows the job text, not that window.
- Ingredients are counted in inventory only. `charutils::getItemCount` sums every container.

Craft assignment is the table at `bot_trade.cpp` line 76. The name hash is FNV-1a, so it does not change between runs. Bit 0 picks the alt craft (alchemy or clothcraft for WHM, BLM, and the other mage rows). Bit 1 adds cooking as the second craft unless the main craft is already cooking. Guild positions are the classic NPCs in `data/zones/*/npcs.yaml` (Cheupirudaux 231, Mevreauche 231, Ghemp 237, Reinberta 235, Ponono 241, Faulpie 230, Peshi Yohnts 241, Abd-al-Raziq 234, Piketo-Puketo 238). San d'Oria smiths stand at Mevreauche; everyone else at Ghemp. The stand point is `spotNear` the NPC, 1.5 to 3.5 yalms, once that zone is loaded.

Neighbor zones are a copy of `neighborZones` in `bot_ai.cpp` (line 1038). That function is in an anonymous namespace, so it was not moved.

## Test plan (M1RV)

Copy `FISH_CHANCE` and `CRAFT_CHANCE` into the server's `settings/bots.lua`. For a forced try, set both to `100` and `GATHERING` to false, then put them back. `HUNT` stays true. The bot must be logged out while the SQL runs, unpartied, not a citizen, and either in a zone with a real player or under `SOLO_ACTIVE` in a starting area. Restart map so `loadTradeData` runs. The startup line is `bots: trade data: <areas> fishing areas, <rods> rods, <baits> baits, <fish> fish, <recipes> recipes`.

Empty inventory slots are `itemId` 65535, `location` 0. Update those rows; do not insert new slots.

```sql
SELECT charid, charname, nation FROM chars WHERE charname = 'Botname';

UPDATE char_inventory SET itemId = 17391, quantity = 1
 WHERE charid = ? AND location = 0 AND itemId = 65535 LIMIT 1;   -- willow fishing rod
UPDATE char_inventory SET itemId = 17396, quantity = 20
 WHERE charid = ? AND location = 0 AND itemId = 65535 LIMIT 1;   -- little worm

INSERT INTO char_skills (charid, skillid, value, rank) VALUES (?, 48, 0, 0)
 ON DUPLICATE KEY UPDATE value = VALUES(value);
INSERT INTO char_skills (charid, skillid, value, rank) VALUES (?, 50, 0, 0)
 ON DUPLICATE KEY UPDATE value = VALUES(value);                   -- smithing, tenths

UPDATE char_inventory SET itemId = 4096, quantity = 12
 WHERE charid = ? AND location = 0 AND itemId = 65535 LIMIT 1;   -- fire crystal
UPDATE char_inventory SET itemId = 640, quantity = 36
 WHERE charid = ? AND location = 0 AND itemId = 65535 LIMIT 1;   -- copper ore, 3 per bronze ingot
UPDATE char_inventory SET itemId = 641, quantity = 12
 WHERE charid = ? AND location = 0 AND itemId = 65535 LIMIT 1;   -- tin ore
```

Fishing. A bot already in West Ronfaure (zone 100) fishes in place. That zone's only area is whole-zone `Knightwell`. Expect:

- `bots: Name goes fishing at West Ronfaure (Knightwell)`
- `bots: Name caught Moat Carp` (or whatever actually bit; the name is `prettyName` of the item)
- `bots: Name stops fishing: 12 casts` (the number is the random limit, 10 through 20)

Other stop lines, when that happens: `no bait`, `no rod`, `rod broken`, `fewer than 3 free slots`, `attacked`, `party invite`, `a player talking`, `15 minutes`, `cannot fish`, `idle`. No rod and no bait, before a trip starts: `bots: Name has no usable rod or bait`. Southern San d'Oria has no `fishing_area` row. A bot there uses a neighbor from the city list (West Ronfaure is one) and only if `findCamps` has a spot in that zone.

Crafting. WAR and PLD smith. Recipe 10002 is bronze ingot (smith 2, fire crystal, copper ore x3, tin ore). Recipe 10001 is beastcoins, not this test. Nation 0 stands in Northern San d'Oria; any other nation stands in Metalworks. With the materials above and at least one free slot:

- `bots: Name goes crafting (smithing) in Metalworks` (or `Northern San d'Oria`)
- `bots: Name synth NQ Bronze Ingot`, or `synth HQ Bronze Ingot`, or `synth break`
- `bots: Name smithing skill up to 0.1` when a skill-up lands (one decimal, the new skill)
- `bots: Name stops crafting: 8 synths` (the number is the random limit, 5 through 12)

Other stop lines: `no materials`, `inventory full`, `party invite`, `a player talking`, `15 minutes`, `cannot synthesize`, `idle`. With no copper, tin, or crystal, the trip does not start. Copper ore's `BaseSell` is 3, tin is 10, fire crystal is 15, so the line is `bots: Name needs Chunk Of Copper Ore (640) to craft` and `Bot::needItem` is 640. A THF's main craft is goldsmithing; copper ingot is recipe 20004 (goldsmithing 3, fire crystal, copper ore x4, result 648), not the bronze test.

## Assumptions

Not checked against a running map. This tree was not compiled.

- The minigame is not played arrow by arrow. The server trusts the stamina value in the end packet. The wait is inferred from `GetHookTime`, the `hookDelay - 2` check, and `timelimit` (the struct comment says the client multiplies it by 60). That frame conversion was not confirmed.
- `map.FISHING_ENABLE` and `map.FISHING_MIN_LEVEL` on M1RV were not read. If fishing is disabled, the cast fails and the stop line is `cannot fish`.
- Not every `fishing_catch`, `fishing_group`, and `fishing_fish` row was read. The load uses the same columns as `LoadFishingAreas` / `LoadFishItems`.
- A hooked monster is logged as `a monster` and then released on stop. `CatchMonster` was not followed past that.
- Guild coordinates are from yaml, not from a loaded zone. Abyssea and `[S]` NPCs with the same names were ignored.
- `content_tag` other than empty is skipped so a 75-era map does not get `CancelBadRecipe`. That is a reading of the tag, not a check of `IsContentEnabled` on every tag.
- The skill band is the job's `+0..+10`, not `doSynthSkillUp`'s modern window.
- Rod `min_rank` / `max_rank` are fish-ranking limits inside `ReelCheck`, not a gate on starting. "Can use" is: id is in `fishing_rod` or `fishing_bait`, the item's skill is Fishing, and `getReqLvl()` is at most the bot's level. Willow's broken rod id is 485, which is not in `fishing_rod`.
- A whole-zone area that sorts first hides later sub-areas. The bot follows that, so the logged area can be the whole zone even when a pond polygon exists later in the table.
- Southern San d'Oria has no fishing area. Getting from there to water depends on `findCamps` returning a spot in a neighbor zone.
- `char_inventory` already has one row per slot. The test updates `itemId` 65535 while the character is offline. Slot 0 versus 1 was not exercised; the code walks slots `1..GetSize()`, matching `bot_gear.cpp`.
- A bot's PAI is ticked when its zone is owned by this process (`zone_entities.cpp` line 1946). A zone owned by another process was not checked.
- `HashNo` on `0x096` is not validated.
- Ingredient columns are counted as a sorted list. The table's insert trigger keeps them in order.
- `BaseSell` 0 is treated as unsellable, so a priced ingredient is the "cheapest". If every gap has `BaseSell` 0, the lowest item id wins.
- After the trip, the existing bag purge can still delete crystals, ore, and fished items that are not in `fishing_fish`. Rods, bait, and `fishing_fish` ids are kept. Gathering already worked this way for its yield once the trip ended.
- A level-up `prepare` while fishing does not swap the rod off. After the trip, prepare may put the job's ranged weapon back, and it no longer deletes the rod.
- Idle bots do not keep a trip running. The 15 minute clock still applies on the next think if they are active again only after `stop` already ran for `idle`.
- Citizens never reach this branch (`citizenAct` returns first). `startFishing` / `startCrafting` also refuse a citizen, a party, a mog house, and `/healing`.

## Review (Claude, 2026-11-25)
- New file bot_trade.cpp: the server's Modules.cmake globs *.cpp, but only at configure time. Re-run cmake on M1RV before ninja or it will not be compiled (link errors for loadTradeData / startFishing / startCrafting).
- Bots need a rod + bait and crystals + ingredients to start; nothing buys them yet (Z1 farming feeds needItem).
