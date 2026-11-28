# SCALE design: 1,000 to 5,000 bots on one LandSandBoat world (2026-11-27)

Design only. No C++ was written. Line numbers are `lsb-bots-job-sync` unless the path starts with `server-grokbuild`. Estimates are marked. The 543-bot numbers are the ones in `JOB_SC_DESIGN.md`.

The published 61–87 ms average and 310–681 ms worst are the **bot module tick**, not the whole map tick. `tick()` times itself and logs `bots: tick …` once a minute (`bot_module.cpp:738-753`). That function is one non-yielding job on the main thread every 400 ms (`bot_module.cpp:626`, `server-grokbuild/src/map/map_constants.h:44-50`). `CZoneEntities::ZoneServer` is a second 400 ms job (`server-grokbuild/src/map/zone.cpp:1125-1129`) and is **not** inside that timer. The watchdog kills the process when the main thread does not check in for 2000 ms, or `main.INACTIVITY_WATCHDOG_PERIOD` if set (`server-grokbuild/src/map/map_engine.cpp:333-343`). One `xi_map` has one main thread. M1RV’s 16 cores do not make that thread faster.

**Assumption.** The walking-off band (61–67 ms average, 310–427 ms worst) is mostly the idle path: every bot still runs `think` down to the idle return. Walking-on (54–87 ms average, 495–681 ms worst) did not move the average and did raise the worst tick, which matches a minority repathing while the rest still pay the idle floor. It was not re-measured here, and the settings of that run (`ACTIVE_EVERYWHERE`, `MOVE_MISSIONS`, `PATH_GUARD`) were not in the job text.

## 1. Where the tick goes

Per-bot average from the log, 543 online (500 pool + 25 Keystone + 18 JP):

| Run | Average | Worst | Per bot, average | Per bot, if the worst were spread evenly |
| --- | --- | --- | --- | --- |
| Walking off | 61–67 ms | 310–427 ms | 0.11–0.12 ms | 0.57–0.79 ms |
| Walking on | 54–87 ms | 495–681 ms | 0.10–0.16 ms | 0.91–1.25 ms |

The even split of the worst tick is an upper bound, not a measured per-bot cost. A few `findCamps` walks or a handful of Detour queries can make one tick, and the rest of the bots stay near the average.

| Work | When | Scales | In the 61–87 ms number? | What the code does |
| --- | --- | --- | --- | --- |
| Module bookkeeping | Every 400 ms | Linear in online bots, one pass | Yes | Presence, caps, `occupiedZones` once (`bot_module.cpp:973`, `bot_world.cpp:441-460`), then one `think` per bot (`bot_module.cpp:983-1098`) |
| `think` before the idle return | Every bot, every tick, including bots that then stand still | Linear, and **bots × mobs in that zone** inside `combatTarget` | Yes | `think` starts at `bot_ai.cpp:7374`. `combatTarget` walks every mob in the zone (`bot_ai.cpp:555-572`, called at `8367`) **before** the idle return at `8581-8605`. Packet drain, party and alliance checks, and the census sit on that same path |
| Idle stand | `!active` and not on a trip, a return, or a mission | The floor above. Does not add pathfinding | Yes | Clears the path and returns (`bot_ai.cpp:8578-8605`). `active` is a real player in the zone, `ACTIVE_EVERYWHERE`, or a solo under `SOLO_BELOW` (`bot_module.cpp:1085-1089`) |
| Follow / walk step | A bot that did not take the idle return | Linear in moving bots, per tick | Yes | `follow` (`bot_ai.cpp:837-915`) calls `moveToward` (`5434-5471`). `FollowPath` is the cheap step. A new Detour query runs when the goal has moved by more than the follow distance (`5456-5460`, `pathNear` at `581-597`, `PathTo` at `server-grokbuild/src/map/ai/helpers/pathfind/pathfind.cpp:119-131`) |
| Route search (`MOVE_MISSIONS`) | Mission, hourglass, and bag walks | Capped | Yes, and the cap is why it stays small | 8 new searches or 2 ms per think, sized for about 550 bots (`bots.h:226-237`, `bot_route.cpp:412-426`). Follow and combat do **not** use this cap |
| Height settle | `xz` changed | Linear in bots who moved this tick | Yes | `settle` (`bot_module.cpp:1101`, `bot_move.cpp:321-350`) ray-probes the zone mesh. `PATH_GUARD` uses up to four probes (`bot_move.cpp:154-176`); off, it bisects one downward ray (`124-148`) |
| `PATH_GUARD` destination fit | Destination moved by more than 2 yalms | Spiky, not every tick | Yes | `guardWalk` scans every NPC in the zone once per new goal (`bot_move.cpp:447-538`, called from `walkTo` only when the switch is on, `bot_ai.cpp:6418-6426`) |
| `findCamps` | A leader looks for a camp, or a solo looks for prey | One full walk of every loaded field mob, per look | Yes, on that tick | `bot_world.cpp:139-160`. Party look is at most every 5 minutes per leader (`bot_ai.cpp:129`, `2123`) but many leaders can come due together. Prey look is every 2 minutes (`bot_ai.cpp:111`, `2300`). `JOB_U_NOTES.md` already names this as a watchdog risk |
| Party and alliance follow | Members of a moving party | Linear in members, plus one Detour query each time the leader’s spot is more than ~3 yalms from the cached goal (`kFollowDistance` 3, `bot_ai.cpp:94`) | Yes | Same `moveToward`. A running leader covers more than 3 yalms in one 400 ms tick, so followers repath often. **Estimate**, not timed: a short Detour query is a few tenths of a millisecond; a long one is several milliseconds |
| Logging | Events, plus the once-a-minute tick line | Not per tick unless something logs every bot every tick | Yes when it fires | A step over 200 ms is logged (`bot_module.cpp:53`, `1022-1029`). Chat HTTP is a detached thread (`bot_chat.cpp:1517`), not the tick |
| DB on the bot tick | Login, logout, handoff, level-up | Per event, not per step | Yes when it fires | Bots do not send `0x015`, and that packet is what flags a position write (`server-grokbuild/src/map/packets/c2s/0x015_pos.cpp:82-106`). Walking does not write `chars` every step. A handoff does: position save, `chars` update, session retarget (`bot_module.cpp:2528-2587`). Level-up calls `SaveCharExp` on the main thread (`server-grokbuild/src/map/utils/charutils.cpp:1763-1765`) |
| Zone rebuild and char tick | Every zone, every 400 ms | Linear in entities in the zone, then **bots × nearby bots** for packets | No | `rebuildSpatialGrid` is O(entities) (`server-grokbuild/src/map/zone_entities.cpp:835-869`). Each char is ticked (`2045-2053`, `1928-1959`) and `PostTick` runs from `PAI::Tick` (`server-grokbuild/src/map/ai/ai_container.cpp:570`) |
| Who sees whom | A moving char with `UPDATE_POS`, at most every 250 ms (`server-grokbuild/src/map/entities/char_entity.cpp:1224-1232`) | Linear with a cap when spread out; quadratic in one crowd before the cap | No | Render and PC sync are 50 and 45 yalms, at most 32 other PCs (`zone_entities.cpp:80-86`). Position updates use the spatial grid (`1467-1507`). `PushPacket` for in-range actions still walks **every** char in the zone (`1563-1574`). `SpawnPCs` runs for `requestedInfoSync`, which `0x015` sets. Bots never send that packet, so their own spawn lists go stale; the hunt does not use them (`ForEachMob` above) |
| Mob AI | Spawned mobs near someone | Mobs in loaded zones, every zone tick | No | Mob tick is per mob (`zone_entities.cpp` mob loop before the char loop). Aggro of players is tied to spawn lists (`tapMobAggro` from `SpawnMOBs`, `969-993`). A bot who never sends `0x015` does not refresh that list. Parties still pull by walking the mob list themselves |

Linear costs: the idle `think` floor, `FollowPath`, `settle`, one `ForEachMob` per bot, persist of flagged rows.

Costs that grow with bots **in one zone**: `ForEachMob` (bots × mobs), follower `PathTo` when a whole party repaths together, `UpdateEntityPacket` and `PushPacket` (bots × bots inside 50 yalms, packet fan-out capped at 32), and `findCamps` when many leaders look up on the same tick (bots × all field mobs on that process, not just the zone).

**Estimate of the floor.** 0.11 ms × 5,000 bots ≈ 550 ms of module tick before any of them path. That already misses the 400 ms interval (`kMainThreadBacklogThreshold` is 200 ms, `map_constants.h:59`) and stays under the 2000 ms kill. It is not a budget for 5,000 bots who are all following and fighting. That case was not the run behind the 61–87 ms average.

## 2. Single-process limits

One `xi_map` should be planned against the **worst** module tick, with zone work on top, and with margin under 2000 ms. A tick that is late does not cancel the next one; they queue on the same thread.

| Ceiling | How it is figured | Bots on one process |
| --- | --- | --- |
| Keep the average module tick near 200 ms | 200 / 0.12 ms, today’s floor, most bots idle | about 1,700. **Estimate** |
| Keep up with the 400 ms interval on average | 400 / 0.12 ms | about 3,300 idle. **Estimate.** Zone ticks still have to run in the gaps |
| Watchdog, if today’s walking-on worst scales with the bot count | 681 ms at 543 bots. 1,200 bots → about 1,500 ms. 1,500 bots → about 1,900 ms | about 1,200 walking before the kill is close. **Estimate.** Wrong if the spike is a fixed `findCamps` rather than per bot |
| All 5,000 playing on one process | Floor alone is ~550 ms, plus uncapped `PathTo` for every follower | No. A party repath of a few milliseconds each, times thousands, crosses 2000 ms |

Code changes that stay on one process, in the order they pay off. None of these were timed; the “saves” column is an estimate against the 543-bot log.

| Change | What | Estimate |
| --- | --- | --- |
| Idle return first | After packet drain and an engaged check, return before `combatTarget`’s mob walk (`bot_ai.cpp:8367` vs `8581`). Idle bots are the whole measured average if the reading above is right | 543-bot average from ~65 ms toward ~15–25 ms if the mob walk and the party bookkeeping are most of the 0.11 ms. Does nothing for a bot who is actually hunting |
| Camp list cache | `findCamps` (`bot_world.cpp:139`) once per level per few minutes, not once per leader. `pickPartyCamp` (`bot_ai.cpp:1580`) and `seekPrey` (`2300`) share it | Removes the 300 ms-class spike `JOB_U_NOTES.md` describes. Average barely moves |
| One navmesh budget | `moveToward` / `follow` / `fight` take a slot from the same 8-plans / 2 ms wall as routes (`bots.h:226-237`). Between queries, `FollowPath` keeps the polyline | Holds Detour time roughly flat while bot count grows. This is the difference between “550 walking” (already budgeted in the comment in `bots.h:233`) and “5,000 followers each calling `PathTo`”. **Estimate:** worst tick at 543 drops from the 681 ms band toward the 300 ms band |
| Stagger the active set | `charid % 4` runs the heavy tail (hunt scan, new path) on one tick in four. `FollowPath` still steps every tick so they do not freeze | Cuts a uniform worst tick by about 4. Does not shrink one 300 ms `findCamps` |
| Bot-only zones skip PC packets | If `occupiedZones` says no real player is here, skip `UpdateEntityPacket` between bots and skip `SpawnPCs`. Bots already hunt with `ForEachMob` | Takes the zone-tick crowd term off the watchdog. A camp of a few dozen is small. A city of several hundred bots inside 50 yalms is the case that matters. **Estimate:** tens to a couple of hundred milliseconds off the zone tick at 1,000 bots in one city, and it grows with the square of the local crowd until the 32-PC cap |
| LOD when no real player is in the zone | `settle` every other moved tick. Followers reuse the leader’s path instead of each querying. Hunt scan every 2–3 ticks | **Estimate:** 2–4× on the per-moving-bot part of the module tick. Real players in the zone keep today’s rate |
| DB | Leave step positions off the database (already true: no `0x015`). Keep logout paced. Batch level-up `SaveCharExp` into the 5 s persist sweep (`map_constants.h:72`, `charutils.cpp:5367`) instead of a synchronous write on the ding (`charutils.cpp:1763`) | Not the 65 ms. It is the spike when many bots ding or hand off on one tick. **Estimate:** a mass ding of 200 bots is a few hundred milliseconds of synchronous SQL today |

After the idle return, the camp cache, and the shared navmesh budget, one process can be aimed at **about 1,000 bots who are really playing**, with the worst module tick hoped under ~800 ms. **Estimate.** 3,000 playing bots on one process is not the plan: the 400 ms interval and one main thread run out even if Detour is capped, because `think` and the zone tick are still per bot. 5,000 on one process is out.

`settings/bots.lua.example` still says `MAX_ONLINE = 36` (`settings/bots.lua.example:12`). The 543-bot run is a test override. The design does not depend on that default.

## 3. Multi-process plan

LSB already assigns zones with `zone_settings.zoneip` / `zoneport`. A process loads `WHERE ip = 0 OR (zoneip = ? AND zoneport = ?)` (`server-grokbuild/src/map/utils/zoneutils.cpp:641-659`). The stock file puts every zone on `127.0.0.1:54230` (`server-grokbuild/sql/zone_settings.sql:36` and the following inserts; **300** zone rows). Freetail’s one map is that shape, or `--ip 0`. Either way Job W leaves `split_` false (`bot_pool.cpp:350-370`, `JOB_W_NOTES.md`).

| Target online | Map processes | Why this many | Where |
| --- | --- | --- | --- |
| 1,000 | 1, then 2 if the worst tick at 1,000 is over ~800 ms | Section 2’s one-process hope, after the optimisations | One machine |
| 3,000 | 4 | ~750 playing bots each, under the one-process hope. Hot cities and starter zones are their own processes, not a 750-bot slice of a random id range | One machine if RAM holds (section 4), otherwise two |
| 5,000 | 6 to 8 | ~600–850 each. Two of them exist only so the three nations’ starter zones and the three cities are not sharing a thread with a full camp band | Two machines. One box would be 8 main threads plus MariaDB plus world, search, and connect |

Split by **who is busy**, not by an equal zone count. `localOnlineCap` today does the opposite: it divides `MAX_ONLINE` by how many zones the process loaded (`bot_pool.cpp:416-430`). A process that owns Jeuno and one that owns 80 empty dungeons get the same cap if the zone counts match.

| Process role | Zones to put on it | Why |
| --- | --- | --- |
| Sandoria starters | West and East Ronfaure (100, 101), and the low camps those bots walk to (La Theine 102 is the 6–15 camp in `bot_camps_data.h:21`) | `SOLO_BELOW` logs into the nation’s two zones (`bot_world.cpp:235-238`). They outgrow one and `travel` to the other |
| Bastok starters | North and South Gustaberg (106, 107), Konschtat (108) | Same |
| Windurst starters | West and East Sarutabaruta (115, 116), Tahrongi (117) | Same |
| Cities | The four Sandoria zones, or the four Bastok, or the four Windurst, or the four Jeuno (230–246, listed in `JOB_X_NOTES.md`) | Citizens, auction house, home points, parties forming. A city process should not also own a high-level camp |
| One level band | The camp rows in `bot_camps_data.h:20-57` for that band, **and** the city those parties stand in before they head out | `pickPartyCamp` drops any camp that is not local (`bot_ai.cpp:1585`). A city process with no field, or a field process with no city, cannot form a party and then camp |

300 zones / 6 processes is about 50 zones each. That average is only a starting cut. The starter and city rows above are the ones to peel off first. Empty endgame zones can share a process. Instances stay with the zone that owns their entrance.

### Job W handoff

| Piece | State |
| --- | --- |
| Detect split, claim `owner_port`, publish `handoff_zone`, poll every 3 s, expire at 60 s | In the module (`bot_module.cpp:50`, `815-818`, `2501-2600`; columns in `JOB_W_NOTES.md`) |
| Keep `accounts_sessions` so `accounts_parties` does not cascade | W2 (`bot_module.cpp:2580-2587`). A party row can survive the zone change |
| One map, today’s Freetail | Unchanged while there is a single endpoint or the process serves every zone (`bot_pool.cpp:350-370`) |
| Distinct `zoneport` per process | Required. The module compares ports, not IPs (`bot_pool.cpp:410-413`, `JOB_X_NOTES.md`) |
| Leader walked to the other process ahead of the party | **Missing.** The member waits 60 s and then leaves (`bot_ai.cpp:132`, `8549-8564`). `follow` cannot see a character on another process (`GetChar` / `GetZone` are `g_PZoneList` only) |
| Camp on another process | **Missing.** `pickPartyCamp` skips it (`bot_ai.cpp:1585`). The party logs `no camp` (`2158`) instead of handing off |
| Invites, tells, orders | This process’s `online_` only. A bot on the other map is not invited |
| Keystone and JP caps | **Not** divided by `localOnlineCap`. Each process’s target is the full `KEY_BOTS_ONLINE` / `JP_BOTS_ONLINE` (`bot_module.cpp:805-806`). `claimBot` stops a double login, so they still come up once, all on whichever process wins the claim. They will pile on the city that process happens to serve |
| Mass handoff | Each bot is several synchronous statements on the module tick (`bot_module.cpp:2528-2587`). A party of six is fine. A zone line with a few hundred bots on one tick is a spike. **Estimate:** a few milliseconds of SQL per bot |

W is ready to move a character and keep the party row. It is not ready to keep a party playing across the cut. The missing behaviour is: the whole party hands off to the camp’s process (or the leader’s process) instead of the member leaving, and `pickPartyCamp` may choose a remote camp in order to do that.

### World, search, connect, database

Bots have no TCP client. They are `CCharEntity` objects and one `accounts_sessions` row each (`README.md`). Connect’s `LOGIN_LIMIT` is per IP and defaults to 0, unlimited (`server-grokbuild/settings/default/login.lua:41`). Connect is not in the bot path after the account exists.

| Service | At 5,000 bots | Limit that matters |
| --- | --- | --- |
| World | One process. IPC every 100 ms (`map_constants.h:75`). Party and tell routing reads `accounts_sessions` by `charid` (`server-grokbuild/src/world/ipc_server.cpp:69`) | Lookup cost, not a connection per bot. A cross-map party reload is one IPC, not a tick cost |
| Search | `/sea` with no filter joins every session to chars, look, stats, profile, flags, and parties, then sorts by name (`server-grokbuild/src/search/data_loader.cpp:379-393`) | One heavy query when a player searches. 5,000 rows is acceptable if it is not on the map thread. Do not let bots issue searches |
| Map DB connections | One MariaDB connection per thread that has queried, thread-local (`server-grokbuild/src/common/database/caching_database.cpp:43-45`). Worker count is `hardware_concurrency - 1` (`server-grokbuild/src/common/scheduler/scheduler.h:201`) | 16-core box: about 16 connections per `xi_map`. Eight maps ≈ 128, plus world, search, connect. **Assumption:** the server’s `max_connections` is still the MariaDB default of 151. That is tight at 8 maps. Raise it, or pin each map to fewer worker threads |
| Writes | Position is not per step. Persist sweep every 5 s writes only flagged rows (`map_engine.cpp:260-264`, `persist_batch.cpp:54-91`). Handoffs, dings, auction rows, and delivery-box updates are the real write rate | **Estimate:** a few dozen handoffs per minute is nothing. The risk is many bots winning items or listing on the AH in the same seconds, each as its own statement on a map thread. Batch those. MariaDB on one box can take the row rate; it cannot take 5,000 synchronous round-trips inside one 400 ms tick |
| Memory per process | Not measured | **Estimate:** 0.3–1 MB per online character on top of that process’s zones (inventory, AI, packet lists, spawn lists). 800 bots ≈ 0.3–0.8 GB. Navmeshes and mob lists for the zones that process loaded are the larger term and are why splitting zones also splits RAM. Do not run eight processes that each load all 300 zones |

## 4. Hardware

M1RV as given: 16 cores, 15 GB RAM, WSL, one `xi_map`. The 543-bot process already fits, because it was running. Nothing here measured that process’s RSS.

| Role | What M1RV can carry | What it should not carry |
| --- | --- | --- |
| One map, today’s code | The measured 543, worst tick 681 ms with walking on, still under the watchdog | 3,000 playing bots |
| One map, after section 2 | About 1,000 playing. **Estimate** | A second full copy of all zones beside it, if the first process plus MariaDB is already most of 15 GB. **Unknown until RSS is read** |
| Several maps | 2 to 4 processes **if** each loads only its zones and the sum of RSS plus MariaDB stays under ~12 GB, leaving room for WSL | 6 to 8 maps. Worker threads are `cores - 1` **per process** (`scheduler.h:201`). Four maps on 16 cores is already 60 worker threads plus 4 main threads. Cap worker threads when the second map is added |
| Database | MariaDB on the same box as one or two maps | MariaDB on the same box as 5,000 bots’ maps and the search server’s full-table `/sea` |

Tylenol and Shitling are options only. Their core count, RAM, and whether they are free were not in this tree. They are not assigned a stage below. If one of them is a similar 16-core / 16 GB box, it is a second map host for stage C, not a bigger single `xi_map`. If it is smaller, it is a poor place for MariaDB.

Network: bot traffic does not leave the host. Real clients do. Cross-machine maps add a ZMQ hop on the handoff (session row points at the other host’s `zoneip`, `bot_module.cpp:2585-2587`). That hop is seconds, on the 3 s poll, and it is fine. It is not a reason to keep 5,000 bots on one host. The database stays on one machine so `accounts_sessions` and `chars` have one writer. Maps on a second machine need a low-latency path to that database; a Wi-Fi hop will show up as handoff and ding stalls. **Assumption:** the house LAN is wired between these machines. Not checked.

## 5. Gameplay limits

5,000 characters do not fit the camps as one crowd. The planner’s job is to keep each zone at a party count the mobs can feed.

| Place | What breaks | How to spread |
| --- | --- | --- |
| Camps | 37 camp rows (`bot_camps_data.h:20`). Parties are 6. Another party within 40 yalms is blocked (`bot_pull.cpp:1278-1286`). 5,000 / 6 ≈ 830 parties. Spread over 37 zones that is ~22 parties per zone, and a low band has one to three zones, not 37 | Cap parties per camp zone. **Estimate:** 8–15 in a large field (La Theine, Tahrongi), 4–8 in a dungeon. Overflow goes to the next zone in the same level band, then waits in town. The 40 yalm rule already does this if `pickPartyCamp` can see those zones |
| Claims and NMs | One claim per mob. `findCamps` only takes `MobType::Normal` (`bot_world.cpp:153`). Table camps name a few notables (Antares in Halvung, `bot_camps_data.h:56`) | Mission and NM steps stay one party. Do not send a second party to a mob that is not `Normal`. Extra parties hunt the surrounding normals |
| Starter zones | Six zones, two per nation (`bot_world.cpp:194-202`). Everyone under `SOLO_BELOW` logs in there. The owner is raising non-beastmen counts and respawn; beastmen camps are unchanged by that note | Fresh bots are split across all six zones, not one nation. When a zone’s unclaimed normals inside 30 yalms (`kHuntRange`, `bot_ai.cpp:109`) are gone, `seekPrey` already walks to the nation’s other starter (`bot_ai.cpp:2251-2326`). Raise the count until a zone holds the solos standing in it. **Estimate:** a few dozen hunting solos per starter zone, not hundreds. Hundreds belong in the 6–15 camps (102, 108, 117), which are a separate process from the city |
| Cities | Parties form here. Citizens, AH, home point, mog house. Visibility is the quadratic case (section 1) | Cap bots in a city who are not inside a mog house. **Estimate:** 40–80 per city zone so a real player can still see people and the zone tick stays small. Everyone else is in a field. Mog house is per character and does not crowd the zone mesh; it still should not be where 1,000 bots idle, because they still `think` |
| AH and delivery box | One `auction_house` table. Search counts listings with a join (`data_loader.cpp:309-314`). Many bots bidding the same stack serialise. Delivery-box and storage writes are per character but on the map thread | AH use is a small rotating set, not 5,000 window-shoppers. Citizens who stand at the counter are the cap, not the pool. **Estimate:** tens of AH actors per city, not hundreds |
| Parties crossing a process | Section 3. A party whose camp is on another map currently does not go | The camp and the city for that level band share a process, so the common head-out never hands off. A nation mission that must cross nations is the handoff case, and the whole party goes together |

The goal planner should assign a party to a (zone, spot) that is under the party cap, in the level band, and on the same process as the city they formed in. A bot with nothing to do stands in a field camp’s town, not in a starter zone that is already full of solos.

## 6. Staged plan

Each stage is a later Grok job. Measure on the test server. Do not point Freetail at a split until stage B’s party handoff has been watched. The line to watch is the existing `bots: tick` log (`bot_module.cpp:752`), plus RSS, plus the zone tick if a section timer is added. Watchdog period on that host was not read; confirm it is still 2000 ms before calling a 900 ms tick safe.

### (a) One process

| Job | Target | Measure |
| --- | --- | --- |
| A1. Time the sections | 543, same settings as the published run | Milliseconds in idle `think`, `ForEachMob`, `PathTo` / `FollowPath`, `settle`, and `ZoneServer`, logged once a minute next to the existing line. This confirms or kills the “idle floor” reading |
| A2. Idle return before the mob walk, and a cached `findCamps` | 543, worst module tick under 200 ms with walking off | The same log. No `bots: … took N ms` warnings (`bot_module.cpp:1028`) on the camp look |
| A3. Shared navmesh budget for follow and combat | 543 with walking on, and with parties actually following, not only mission walks | Worst module tick under 400 ms. Route budget in `bots.h:226-237` still holds |
| A4. No bot-to-bot position packets in a zone with no real player | 543, `ACTIVE_EVERYWHERE` off, one crowded camp | Zone time for that zone drops. A real player walking in still sees the bots |
| A5. Raise the cap | 800, then 1,000, all playing (parties, camps, missions), one map | Worst module tick under 800 ms for ten minutes. No watchdog kill. RSS written down |

Stop at A5 if 1,000 does not fit. Do not start the split in order to hide an uncapped `PathTo`.

### (b) Several maps, one machine

| Job | Target | Measure |
| --- | --- | --- |
| B1. Two processes, distinct ports | Starters of one nation on map A, the matching low camp and city on map B. 200 bots | Startup lines `split mode: 2` (`bot_module.cpp:601-604`). No double session. A party head-out that stays on one map never logs `handed to map` |
| B2. Party handoff | The gap in section 3: remote camp is chosen, the party hands off, members are still in that `partyid` after `arrived` (`JOB_W_NOTES.md` test step 3, W2) | The leader-away line (`bot_ai.cpp:8563`) does not fire for a camp handoff. It may still fire if a leader zones alone |
| B3. Load caps | Replace the zone-count share (`bot_pool.cpp:425`) with a cap per process written in the settings. Keystone and JP counts are a share, not N copies of 25 and 18 | Each process’s `bots: tick` line stays under the A5 bar. Key bots are not all in one city |
| B4. Fill the box | 1,000 across 2 processes, then 1,500–2,000 across 3 or 4, zones cut as in section 3 | Per-process worst tick, RSS sum under what section 4 allows, handoffs per minute, MariaDB threads. Worker-thread count reduced so four maps do not start 60 workers |

### (c) More than one machine

| Job | Target | Measure |
| --- | --- | --- |
| C1. Database stays, one map moves | 1,000 with the second map on another host, only if a host is actually free | Handoff completes inside the 60 s expiry. Ding and AH writes do not stall the map tick. Search `/sea` time with 1,000 sessions |
| C2. 3,000 | 4 processes, two hosts, hot zones alone as in section 3 | Each map’s worst tick under 800 ms. No host swapping. Party still together after a cross-host camp handoff |
| C3. 5,000 | 6–8 processes | Same tick bar. Starter zones each under the solo cap in section 5. Cities under the city cap. Camp zones under the party cap. `accounts_sessions` count equals online bots, one row each |

Freetail stays one map until B2 has been seen on the test server. Then Freetail can take the same zone cut as B4, at whatever bot count that machine’s RAM allows. Freetail’s hardware was not specified beyond “one map today”.

## 7. Open questions

1. What were `ACTIVE_EVERYWHERE`, `MOVE_MISSIONS`, `PATH_GUARD`, and `SOLO_ACTIVE` during the 61–87 ms run? The idle-floor reading depends on that.
2. Is M1RV’s 15 GB the whole machine or the WSL guest? A larger host under the guest changes how many map processes fit.
3. What are Tylenol and Shitling (cores, RAM, OS), and is either free to take for a map host or for MariaDB?
4. Where does MariaDB run now, what is `max_connections`, and is the watchdog period overridden on the test server?
5. Is 5,000 the number who must be fighting and walking at once, or the number online while many stand idle? Section 2’s one-process number is very different in those two cases.
6. How far are non-beastmen counts and respawn going up in the six starter zones? The solo cap in section 5 should be set from that, not from the estimate.
7. May Freetail’s `zone_settings` change, or is the split test-server-only until a later decision?
8. Should Keystone and JP bots stay on one city process (they mission and talk together), with the pool spread around them? Section 3 currently splits their caps because a full copy on every process would pile them up.
