## 1. Citizens in Jeuno still turn back

Cause: `canVisit` (`bot_citizen.cpp:604`) offers a land neighbour only when `footReach` says the walk fits. That cache and `routeToZone` both priced a straight line, and both treated a dungeon as a road. From Lower Jeuno the shortest line to San d'Oria goes through King Ranperre's Tomb, and the shortest line to Bastok goes through Gusgen Mines and Oldton Movalpolos. Those exits sit close together on the map, so the line is a few minutes. The walk does not finish a multi-floor dungeon, so the bot leaves Jeuno and the trip comes home as `no path` (`bot_citizen.cpp:891` forces that reason on any Go-phase failure after they have left).

The surface roads, which are the ones a player walks, are still inside the old offer. `kFootSlack` 1.25 withholds the last fifth of the 30 minute hop cap, so a straight line under 24 minutes is offered. Surface Bastok is about 23 minutes, Windurst about 21, Selbina and Mhaura about 18. The walk across Lower Jeuno, then Upper or Port, then the fields runs past the wall-clock cap (`bot_route.cpp:6776`). Surface San d'Oria is about 15 minutes, and that is the visit that finishes. The cache also priced the first hop as the middle of Lower Jeuno's three gates. A citizen at the opposite gate is a longer walk, and that is the walk `resume` prices from the character.

Fix: Jeuno citizens and `footReach` from a Jeuno home use one rule. A dungeon zone is not a road (`dungeonZone`, `bot_route.cpp:483`; skipped in `footReach` at `bot_route.cpp:6075` and `bot_route.cpp:6099`, and in `resume` at `bot_route.cpp:1200` and `bot_route.cpp:1242`). The first hop is the walk from the far gate to the exit (`standAt`, `bot_route.cpp:6118`). A straight line past about 17.6 minutes is not offered (`kJeunoSlack` 1.7, `bot_route.cpp:497`; the cache at `bot_route.cpp:5996`; the live plan at `bot_route.cpp:1123`). Other homes keep the 1.25 margin and may still cross a dungeon. From Lower Jeuno that leaves Southern San d'Oria and drops Bastok, Windurst, Selbina, and Mhaura.

Log lines: `bots: <name> (citizen) visits San d'Oria` for the road that fits. No `bots: <name> (citizen) turns back from <city> (no path)` for Bastok, Windurst, Selbina, or Mhaura, because those towns are not offered. A visit that was already outside Jeuno can still log the turn-back.

## 2. Chocobo's Wounds accepted twice

Cause: the accept row matched whenever `getQuestStatus(PChar, 3, 4)` was 0 (`bot_job_data.h:130`, checked in `stepReady` at `bot_mission.cpp:5115`). Two things make that read 0 after the bot has already started the quest.

The licence runs from `MOVE_SERVICES` while `MISSIONS` is off. `missionFinish` then ended every open job cutscene with `kCancelOption` (`1 << 30`) and dropped the trip. Brutus's scene (`scripts/quests/jeuno/Chocobos_Wounds.lua:43`) begins the quest only when the option is 1. Any other option sets `Declined` and leaves the quest available. The trip was gone, the bit was still clear, and the next pass logged `wounds accept` again.

The script writes `Quest[3][4]Prog` in that same finish as `addQuest`. A later save can keep Prog and drop the current bit. `getQuestStatus` (`src/map/utils/charutils.cpp:6270`) only reads the bit, so the accept row matched and the feed rows, which need status 1, did not. The log is one line each time the step is selected (`bot_mission.cpp:6194`). About 47 bots selecting it twice is the 94 lines. The one `wounds feed 2` is a bot who did get the quest and then waited out the era module's Vana'diel day. That wait is `woundsWaiting` and is unchanged.

Fix: a job trip finishes its expected cutscene with the row's option while `MISSIONS` is off (`bot_mission.cpp:2608`), so the first Brutus scene sends option 1 and `addQuest` runs once. The accept row also requires `Quest[3][4]Prog` to be 0 (`bot_job_data.h:130`). When Prog is already at least 1 and the bit is clear, `keepWoundsStatus` (`bot_mission.cpp:5782`, called at `bot_mission.cpp:5976`) puts the bit back the way `addQuest` does, and the feed row for that Prog is the one that matches.

Log lines: one `bots: <name> job quest wounds accept` per bot. Then `bots: <name> job quest wounds feed 1` (and later feeds) once the gausebit wildgrass is in hand and the day timer is open. A second `wounds accept` does not follow a quest that already has Prog set.

## Review fixes

1. Fixed: `dungeonZone` reads `CZone::GetTypeMask` and does not call `loadZone`. `resume` and `footReach` copy an `Edge` before that test, and `relaxLine` copies its `Edge` before `zoneReach` (which does `loadZone` and can reallocate `gEdges`). The other `gEdges` uses in the file are re-read after any load or do not span one.
2. Fixed: the 1.7 cap follows `citizenHomeZone`, so a citizen whose home is not Jeuno keeps the ordinary hop cap on the walk back from Lower Jeuno. Dungeon crossings stay banned on that leg because the trip label is `citizen`.
3. Fixed: every `citizen` plan bans dungeon crossings, including the return from San d'Oria and a replan that starts outside Jeuno. A Jeuno home still uses the 1.7 cap on those plans.
4. Fixed: `footReach` bans dungeon crossings for every home, so a visit into Jeuno is not offered through Oldton or King Ranperre's Tomb. Other homes still use the 1.25 margin.
5. Fixed: the MISSIONS-off cutscene exemption is `woundsTrip` only. A subjob trip and a limit break stay exempt as before. Any other job trip cancels while MISSIONS is off, before battlefield registration.
6. Fixed: `keepWoundsStatus` logs once per character when it puts the quest bit back (`Quest[3][4]Prog` in the line). The bit is still restored.
7. Fixed: the dungeon test uses the loaded zone's type mask, so the tick does not read a zone file for it and those loads are not outside `kFilesPerPlan`.
