# Job Z1 notes

Free bots (no party) pick one activity and keep it until it ends. `ACTIVITIES = false` leaves hunt, seek, in-view gather, and party movement as they were. Fishing and crafting are stubs for Z2. There is no NPC sell.

## What changed

`bots.h`

- `Activity` at `bots.h:171` (`None`, `Solo`, `Farm`, `Gather`, `Fish`, `Craft`, `Seeking`). `None` is idle.
- Bot fields at `bots.h:263-271`: `activity`, `activityUntil`, `nextActivity`, `activityMove`, `activitySpot`, `activityCamp` (`0xFFFF` means a starting-area solo), `wantedItem` (Z2 sets this; this job never clears it), `farmItem`, `farmGoal`.

`settings/bots.lua.example`

- `ACTIVITIES = true` at line 37. Missing at runtime reads as false, which is today's behaviour.
- `FARM_MINUTES = 30` at line 38. A missing or 0 value is treated as 30 so a farm does not end on the first tick.
- `ACTIVITY_WEIGHTS` at lines 40-48. The settings loader only stores scalars, so the table is read from `xi.settings.bots.ACTIVITY_WEIGHTS` on the lua state (`bot_ai.cpp:2281`, `baseWeights`). A missing key keeps the built-in number. The cache follows `settings::detail::generation`.

`bot_ai.cpp`

- Timing at `bot_ai.cpp:95-98`: a new pick at most every 3 minutes, solo and seeking last 30 minutes, census every 10 minutes, bag "nearly full" is under 5 free inventory slots (the same spare count restock already uses).
- `stopActivity` at `bot_ai.cpp:1893` logs `bots: <name> stops <activity>: <reason>` and waits out the 3 minute gap. `stopGather` at `bot_ai.cpp:1919` ends a gather activity through that same line.
- Who is a free bot: `freeBot` at `bot_ai.cpp:2229` (no party, not a citizen, not recruiting, not heading out, not on a return trip). `activityOwns` at `bot_ai.cpp:2243` is that, and the character is alive with status Normal, so the picker can walk.
- Weights at `bot_ai.cpp:2261`: solo 22, farm 14, gather 12, fish 8, craft 8, seeking 36. `adjustedWeights` at `bot_ai.cpp:3037` then adds the name hash (+10 on one slot), +12 solo for BST/RDM/NIN/BLU/SMN, a large solo boost under level 10, moves solo onto seeking when no free camp fits, adds farm when `wantedItem` is set, and zeros farm and gather when the bag is nearly full.
- Solo window at `bot_ai.cpp:2324`: mob level bot-3..bot+1, or bot-1..bot+2 for those five jobs. `pickSoloCamp` at `bot_ai.cpp:2425` uses `kCamps`, `partiesCamping`, and `clusterSpot`. Travel uses `travel` / `walkTo` and only a zone `GetZone` can see.
- Town ids at `bot_ai.cpp:2490`: 230 Southern San d'Oria, 235 Bastok Markets, 241 Windurst Woods, 244 Upper Jeuno.
- HELM zones at `bot_ai.cpp:2536`, from loaded NPCs whose pretty name is in `kHelm` (`bot_ai.cpp:1858`: sickle 1020, hatchet 1021, pickaxe 605). Cached 10 minutes. A bot holding a tool only travels to that tool's points; with none, `giveTool` supplies one on the trip.
- Craft ingredients at `bot_ai.cpp:2697` and `bot_ai.cpp:2747`. Highest craft skill among Woodworking through Cooking; all zero uses the name hash. Cached per craft.
- Farm spawns at `bot_ai.cpp:2790`. Cached per item id. Level is filtered in C++ so every bot shares the cache.
- Start log at `bot_ai.cpp:2911`: `bots: <name> takes up <activity> (<reason>) at <zone>`.
- Census at `bot_ai.cpp:2958`, called from `think` at `bot_ai.cpp:4353` before the event return. The line is the previous tick's counts, so the first line is about 10 minutes after the first free bot, and a bot inside a gather cutscene is included.
- Stubs at `bot_ai.cpp:3493` and `bot_ai.cpp:3505` (`// Z2: startFishing`, `// Z2: startCrafting`). Both return false. The per-tick handlers just above `runActivity` do the same. A false start clears that weight and rolls again, up to six times.
- `runActivity` at `bot_ai.cpp:3662`. The first pick is staggered by the name hash across 3 minutes.
- `think`: death at `bot_ai.cpp:4295`, joining a party at `bot_ai.cpp:4531`, invite at `bot_ai.cpp:4543` (waits while `CanChangeState()` is false, then stops the activity and accepts), seeking flag at `bot_ai.cpp:4617` (only while the activity is Seeking), empty-zone idle skip at `bot_ai.cpp:4732`, and the picker call at `bot_ai.cpp:5015`. Party leaders still take the old hunt / gather / wander branch.

Party formation, the camp table, pulls, aggro, link distance, and NM checks are untouched. `formParties` can still invite a bot who is soloing or farming; accepting the invite ends the activity.

## Database

Farm, one bound `itemId`, drop types normal (0) and grouped (1). Steal (2) and despoil (4) are left out.

```sql
SELECT g.zoneid, g.name, s.minLevel, s.maxLevel, s.pos_x, s.pos_y, s.pos_z
FROM mob_droplist d
JOIN mob_groups g ON g.dropid = d.dropId
JOIN mob_spawn_points s
  ON s.groupid = g.groupid
 AND ((s.mobid >> 12) & 0xFFF) = g.zoneid
WHERE d.itemId = ? AND d.itemRate > 0 AND d.dropType IN (0, 1)
```

Columns, from `..\freetail-server\sql`:

- `mob_droplist`: `dropId`, `dropType`, `groupId`, `groupRate`, `itemId`, `itemRate`.
- `mob_groups`: primary key (`zoneid`, `groupid`). Also `poolid`, `name`, `respawntime`, `spawntype`, `dropid`, `HP`, `MP`, `allegiance`, `content_tag`. `groupid` is not unique across zones, so the spawn join also requires the zone encoded in `mobid`, the same split `instance_loader` uses.
- `mob_spawn_points`: `mobid`, `spawnslotid`, `mobname`, `polutils_name`, `groupid`, `minLevel`, `maxLevel`, `pos_x`, `pos_y`, `pos_z`, `pos_rot`, `spawnHour`, `despawnHour`.

The hunt matches `mob_groups.name` to the live mob with `matchesToken`. Rows with `maxLevel` 0, position 0,0, or an after-era zone are dropped. A spawn is in the solo window when `maxLevel >= bot+lo`, `minLevel <= bot+hi`, and `maxLevel <= bot+hi+3` (a 1-75 group is not a solo target).

Craft ingredients, one literal query per skill because a column name cannot be a bound parameter. `synth_recipes` columns used: `Wood`, `Smith`, `Gold`, `Cloth`, `Leather`, `Bone`, `Alchemy`, `Cook`, `Ingredient1`..`Ingredient8`. The join is `mob_droplist.itemId` in those eight ingredient columns, with `itemId > 0`, `itemRate > 0`, and `dropType` in (0, 1). Skill ids are Woodworking 49 through Cooking 56. Fishing (48) is not a synth craft.

Queries run on a pick (or the first time that craft or item is needed) and are cached. A failed craft or farm query is not cached, so the next pick tries again.

## Sell

Nothing in the module sells to an NPC. `bot_gear.cpp` restock deletes spare loot once fewer than 5 inventory slots are free. A bag under that count gets farm and gather weight 0. The town sell trip is skipped.

## Test plan (M1RV)

Build the map from this folder's `bot_*.cpp`. Put `ACTIVITIES`, `FARM_MINUTES`, and `ACTIVITY_WEIGHTS` into the server's live `settings/bots.lua` (this repo only has the example). Watch the map log.

`ACTIVITIES = false` (or the keys omitted): no `takes up` lines, no census, and the old hunt, seek, and in-view gather logs.

`ACTIVITIES = true`:

- Start: `bots: <name> takes up solo|farm|gather|fish|craft|seeking (<reason>) at <zone>`.
- End: `bots: <name> stops <activity>: <reason>`.
- About 10 minutes after the first free bot, then every 10 minutes: `bots: free bots: solo <n>, farm <n>, gather <n>, fish <n>, craft <n>, seeking <n>, idle <n>`. Fish and craft stay 0 until Z2's stubs return true. The seven numbers are the free bots who reached that tick alive and in a zone. Party members, citizens, and bots who are zoning or dead are not in it.
- An invite logs `stops <activity>: party invite` after a cast, synth, ability, or weapon skill finishes. Auto-attack accepts on that tick. The bot then joins as before.
- Death logs `stops <activity>: died`. Joining a party logs `stops <activity>: joined a party`.

Forcing one activity: set that key to 1000 and the other five to 0, then reload settings. The name hash still adds 10 to one slot, and level still adjusts, so 1000 is what actually wins. Under 10, solo is boosted and the others are halved, so use a bot over 10 when you want farm, gather, or seeking.

- Solo: a bot whose level still sits in a loaded camp (or any bot under 10). Log reason `camp under level` or `starting area`. A camp another party is camping is skipped.
- Seeking: a bot who has outgrown every `kCamps` row (around level 90; the table's top band is the mid-80s) or `seeking = 1000` on a bot who still has a camp. Reason `town`, `camp entrance`, or `staying put`. `/sea` shows the seeking flag only during this activity.
- Farm: `farm = 1000` on a bot over 10 with room in the bag. Reason `item <id>`. It stops with `have <n>` (n is 6..12), `bag full`, `time` (`FARM_MINUTES`), `no mob`, or `zone unloaded`. `wantedItem` is a C++ field with no GM command; Z2 will set it. Until then the item is a random dropping ingredient of the bot's craft.
- Gather: `gather = 1000`, a loaded field zone that has a harvesting, logging, mining, or excavation point, and at least 3 free slots. The existing `goes gathering at <point>` line follows. `GATHERING` and `GATHER_CHANCE` stay on the old in-view path only.
- Fish and craft: the stubs return false, that weight is rolled away, and the census stays 0. Confirm there is no `takes up fish` or `takes up craft` line.

A bag with fewer than 5 free slots should not start farm or gather. Set `FARM_MINUTES` to 1 and confirm a farm logs `stops farm: time` after about a minute.

## Assumptions

These were not checked against a running `..\freetail-server` or a live database:

- `CAttackState::CanChangeState()` stays true for the whole swing, so an invite is not delayed for auto-attack. It waits on cast, synth, ability, weaponskill, ranged, and item, which return false from `CanChangeState()`.
- No shop sell path exists. The bag-full case only clears farm and gather weight.
- HELM points come from loaded zone NPCs (`prettyName` of the script name), cached 10 minutes. `npc_list` was not used; many of those rows are 0,0,0 and live points move. `enterZone` logs the bot out when `GetZone` is null, so an unloaded zone is never the destination. A point whose status is not Normal is treated as hidden once the bot arrives.
- Town ids 230, 235, 241, and 244 are the ones already used by `neighborZones` and `CITIZEN_ZONE`. They were not re-derived from zone yaml.
- Steal and despoil are not farmed. `content_tag` and `mob_groups.spawntype` are not filtered. An NM can appear in the farm query; the hunt still requires `m_Type == Normal`, and a farm whose only spawns are NMs ends `no mob`.
- `mob_groups.name` is what `matchesToken` compares to the mob packet name and script name. It was not checked against every pool's display name. `mob_spawn_points.mobname` is not the string that is matched.
- The zone half of the spawn join, `(mobid >> 12) & 0xFFF`, matches `instance_loader`. MariaDB was not asked to run the statement.
- `getItemCount` walks every container. The server loop's behaviour when a storage pointer is null was not re-tested.
- Craft skill 0 picks a stable craft from the name hash. Recipe skill caps are not applied. Any dropping ingredient of that craft is eligible. Crystals that never appear in `mob_droplist` are not chosen.
- Fish and craft weight is rolled again while the stubs return false, so the seeking share sits a bit above one third until Z2.
- `SOLO_BELOW` still controls login placement and who `formParties` will invite. The activity's starting-area roam does not read `SOLO_BELOW`. With `ACTIVITIES` on, an activity bot does not call `seekPrey`.
- Activity gather does not read `GATHERING` or `GATHER_CHANCE`.
- `formParties` can invite a bot who is mid-activity. That is existing Job V behaviour; the invite ends the activity. `formParties` was not edited.
- "Nearest zone" is the current zone, then `neighborZones`, then any other loaded field. There is no zone-to-zone distance.
- A camp entrance is the cluster spot parties already use, not a zone-line coordinate.
- Solo and seeking end after 30 minutes so the seeking share does not collapse. The job text did not name a solo duration.
- If `xi.settings.bots.ACTIVITY_WEIGHTS` is not in the lua state after `settings::init`, the built-in weights are used.
- Character status during a normal fight was not re-checked. The picker requires `Status::Normal`. Combat still runs from `focusTarget` on the existing fight path while the activity stays set.
- Links were not given a new check. Solo and farm use the same skip `huntTarget` uses (dead, not spawned, engaged, claimed, not Normal, `leaveForPlayers`). `pullable` is only the party pull window and is not used here.
- The M1RV map was not built or run, and the SQL was not executed.

## Z1b

Farm lookups no longer read `mob_droplist`, `mob_groups`, or `mob_spawn_points`. On this server those tables only hold instanced zones, so an open field such as Valkurm Dunes was never a candidate. The loot is on the live mob (`dropList()`). `bots.h` is unchanged.

`bot_ai.cpp`

- `farmIndex` at `bot_ai.cpp:2722`. Built the first time a pick asks which ingredients drop or where an item is farmed, then again only when `g_PZoneList.size()` changes. A farm tick calls `farmSpawns` at `bot_ai.cpp:2809`, which compares that count and does not walk the zones again.
- Zones: non-null entries of `g_PZoneList` that `fieldZone` accepts (outdoors or dungeon, not instanced, not `afterEra`) at `bot_ai.cpp:2737`. A lazy-loaded zone that has not been loaded is not in the list, so it has no mobs and is not a candidate.
- Mobs: `m_Type == Normal` and no master, the NM and fished filters `campMob` uses, and `dropList()` not null (`bot_ai.cpp:2745`). A despawned mob stays in the index at `m_SpawnPoint`. `m_maxLevel == 0` and a point still at 0,0 are left out; a region mob's point is 0,0 until `Spawn()` picks one.
- Drops: each item in `Items`, and each item in a group's `Items`, with a non-zero rate (`farmDrop` at `bot_ai.cpp:2715`). A group whose `GroupRate` is 0 is skipped. Steal is stored with rate 0. Despoil is not a kill drop, so that type is left out, the same as Z1's `dropType IN (0, 1)`. The row is the zone, the packet name (the script name when the packet name is empty), `m_minLevel`, `m_maxLevel`, and `m_SpawnPoint`.
- Craft ingredients: `craftRows` at `bot_ai.cpp:2823` still reads `synth_recipes`, one literal query per skill (Wood through Cook) because a column name cannot be a bound parameter. `craftItems` at `bot_ai.cpp:2865` keeps the ingredient ids that are in the index. The `mob_droplist` join and the always-empty fallback query are gone. A failed recipe query is not cached. The filtered list is rebuilt when the zone count changes.
- Where to stand is unchanged: `spawnFits` at `bot_ai.cpp:2925` (max level at least bot+lo, min level at most bot+hi, max level at most bot+hi+3) and `pickFarmPlace` at `bot_ai.cpp:2930` (this zone, then a neighbor, then any other loaded field; an empty camp preferred). `pickFarmPlace` and `runFarm` read the index through `farmSpawns`. `runFarm` still matches the recorded name with `matchesToken`.

### Farm test (Valkurm Dunes)

Valkurm Dunes has to be loaded. An unloaded lazy zone is not a candidate.

Use a level 15 bot whose highest craft is Leathercraft, which uses Lizard Skin (item 852), over level 10, with room in the bag. Set `farm = 1000` and the other five weights to 0, then reload settings. The ingredient is still a random dropping ingredient of that craft, up to 8 tries. When the log is `bots: <name> takes up farm (item 852) at Valkurm Dunes`, the spot is a Hill Lizard and the hunt targets `Hill_Lizard`.

Hill Lizards in Valkurm are level 15-17, inside the solo window (a normal job wants mob level bot-3..bot+1, and max level at most 3 above that; BST, RDM, NIN, BLU, and SMN want bot-1..bot+2). From San d'Oria, Windurst, Jeuno, or Valkurm itself, that is the zone a level 15 bot picks for Lizard Skin. Three other loaded families also fit the window and lose a tie on zone id: Konschtat Mist Lizards (11-12, zone 108), Fort Ghelsba Sentry Lizards (11-14, zone 141), and Yughott Riding Lizards (12-15, zone 142). A bot standing in Bastok has Konschtat as a neighbor, so that bot goes to the Mist Lizards instead. A bot already in Fort Ghelsba or Yughott stays there.

The map was not built or run for this change. The Hill Lizard levels are from `data/zones/valkurm_dunes/mobs.yaml`.
