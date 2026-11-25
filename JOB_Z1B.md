# Job Z1b: farm lookups must use the live mobs, not the instance-only SQL tables (2026-11-25)

Job Z1 (this branch, `JOB_Z1_NOTES.md`) finds craft materials and the mobs that drop them with `mob_droplist`,
`mob_groups` and `mob_spawn_points` (`bot_ai.cpp` ~2700-2810). On this server those tables only hold **instanced**
zones: `..\freetail-server\sql\mob_spawn_points.sql` has 6642 spawns in 21 zones and nothing for Valkurm Dunes (103)
or Qufim Island (126). Open-world mobs come from `data/zones/<zone>/mobs.yaml`, loaded by
`..\freetail-server\src\map\data\datasets\zones\mobs\` into each `CMobEntity`. Every mob has its loot at runtime:
`CMobEntity::dropList()` -> `const DropList_t*` (`src/map/entities/mob_entity.h:82`, `src/map/utils/itemutils.h:70-96`:
`Items` of `DropItem_t{DropType, ItemID, DropRate}`, and `Groups` of `DropGroup_t{GroupRate, Items}`).

Do:
1. Replace the farm lookups with an in-memory index built from live mobs: for every zone in `g_PZoneList` (non-null,
   field zones, not `afterEra`), `ForEachMob`: a normal mob (`m_Type == Normal`, no master, the same filters
   `campMob` uses for NM/fished) whose `dropList()` is not null. For each item in `Items` and in every group's `Items`
   with a non-zero rate, record `itemId -> {zone, mob name, m_minLevel, m_maxLevel, m_SpawnPoint}`. Build it once,
   lazily on the first farm pick, and rebuild it when the set of loaded zones has changed (cheap check: zone count),
   never per tick.
2. "Ingredients of a craft that mobs drop" = `synth_recipes` ingredients of that craft (keep that query) that appear
   in this index. Remove the `mob_droplist` joins and the always-empty fallback query at ~2742.
3. Picking where to farm: same solo-safe level window and travel as Z1 today, using the index entries.
4. Lazy-loaded zones that are not loaded have no mobs: they are simply not candidates. Say so in the notes.

Only edit bot_*.cpp and bots.h in this folder, and append a `## Z1b` section to `JOB_Z1_NOTES.md` (what changed,
file:line, and an updated farm test step for Valkurm Dunes: a level 15 bot with a craft that uses Lizard Skin should
pick Hill Lizards there). Never edit `bot_camps_data.h`, `..\freetail-server`, or other folders. No git commands that
change anything.
