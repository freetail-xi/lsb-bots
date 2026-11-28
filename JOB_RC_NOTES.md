# Job RC notes

Could not compile here. New calls are functions this module already uses (`zoneLocal`, `zonePort`, `splitMode`, `queueHandoff`, `zonePassHolds`, `routeToZone`, `findCamps`, `db::preparedStmt`, `ShowInfoFmt`). Nothing outside this folder was edited. `settings/bots.lua` was not touched.

## What changed

**A remote camp can win, in split mode only.** `zoneLocal` is still how a zone is told apart. A loaded camp is preferred. A camp on another map pays `kRemoteHopWeight` (40) per zone-line hop on top of the same level-fit cost the table already uses (`bot_ai.cpp:2651`, `bot_ai.cpp:2896-2902`). `bestRemoteCamp` returns immediately when `splitMode()` is false. It skips a row this process runs, a port of 0, this process's own port, a starter or a 102/108/117 field, and a zone `zoneReach` cannot land in. Parties already walking to a zone (the outings map) sort ahead of the hop score, and two scores within one hop are picked at random. The landing is the zone-line position that first enters that zone.

`pickPartyCamp` (`bot_ai.cpp:2926`) still builds its list from `findCamps` and still drops a zone that is not local. That list never contains a camp this process does not run. When the list is empty, or when split is on and no loaded row's `lo`/`hi` still covers the party (`localRowCovers`), `bestRemoteCamp` supplies the camp. A camp `findCamps` kept in a zone with no table row still covers. A city party at 20–25 is past Valkurm's hi 18, so Jugner is the row even if `findCamps` still saw a dune mob. With one map the remote call returns empty and the old local choice runs, including `bots: <leader>'s party has no camp to head to (avg <n>)` when nothing loaded fits (`bot_ai.cpp:3543`).

`pickTableCamp` keeps today's sort among loaded rows (party count, level fit, travel, then a random choice of the top two). A remote row is added only in split mode. It wins only when the local list is empty: a local row whose band still contains the level is kept. Its `inRange` stays 0: those mobs are not loaded here. `autoCamp` (`bot_pull.cpp:1258`) is unchanged. It starts a pull in the zone the leader is already standing in. It does not choose a destination. The head-out that uses `pickPartyCamp` / `pickTableCamp` returns before `autoCamp` on that tick. Once the party is standing in the camp zone, `autoCamp` can pull there the same way it does today.

**Getting there.** `startHeadOut` logs the extra line when the chosen camp is not local, and still logs the existing head-out lines (`bot_ai.cpp:3558`):

```
bots: party <leader> heads to remote camp <zone> (map <port>)
```

`<zone>` is the camp zone id. `<port>` is `zonePort` of that zone. For the B2 cut that is Jugner 104 and map 54230.

The leader calls `routeToZone` with the trip name `"camp"` and the camp's zone-line landing when `moveMissionsOn()` is on, and `travel()` when that switch is off. Members in the same zone follow. After the leader's character is gone, each member walks the same route. `joinOuting` copies a remote outing even when `nextHeadOut` is still in the future (`bot_ai.cpp:2758`), so the member has `returnUntil` set before the leader is destroyed. That is what keeps the leader-away block from starting: it still requires `returnUntil` unset (`bot_ai.cpp:13876`).

`routeToZone` walks zone lines, a Home Point, and a Survival Guide the way it already does. At the first hop whose destination is not local, and whose goal is not local, it does not call `tryCross`. `tryCross` sets `requestedZoneChange`, which inserts the character into `m_charsToChangeZone`; the pending-zone path then calls `handoff` without the zone-pass wait. The camp path calls `queueHandoff` instead (a zone line, a warp spell after the cast, a Home Point or Survival Guide after the gil is paid, and a ferry or dungeon exit once the bot is at the dock or the door). `handoffCampGoal` returns `Holding` while `zonePassHolds` is set, and also while an event, a harem gate, a move swap, or a zone loop would stop `travel()`. A priced bazaar ends the walk; clearing the prices calls `travel()`, which queues the row. It does not write the row while any of those holds are up. When the row is queued the destination is `walk.goal`, the camp zone, at the camp landing, not the first zone past the gate. From Southern San d'Oria that gate is West Ronfaure 100, which is already on map A; the handoff zone is still 104. A failed walk falls through to `travel` (`bot_ai.cpp:13989`), which already `queueHandoff`s a remote zone and returns without setting `requestedZoneChange` when `zonePassHolds` is set (`bot_ai.cpp:9870-9896`). `instantTarget` sends that fallback at the camp landing (`bot_route.cpp:3179`). `takeHandoffs` still waits on `zonePassHolds` (`bot_module.cpp:1920`).

The existing handoff is unchanged: no `Shutdown`, the session row is updated rather than deleted, so `accounts_parties` does not cascade. The leader's character is destroyed at the end of the tick, then each member's. The publish line is the one already at `bot_module.cpp:3887` (wording not changed):

```
bots: <name> handed to map <port> (zone <zone>)
```

**Arrival.** `pollHandoffs` still logs `bots: <name> arrived from map <port> (zone <zone>)` (`bot_module.cpp:3906`) and then `bots: <name> logged in (<n> online)`. After `arrivedAt` is set it calls `noteRemoteParty` (`bot_module.cpp:3920`, `bot_ai.cpp:8059`). That runs only in split mode, only in a zone that has a party camp row. It counts `accounts_parties` for this `partyid` (`m`) and how many of those charids are in this zone (`n`), and logs when `n` increases:

```
bots: party <leader> arrived at <zone> (<n>/<m> members, partyid <id>)
```

The in-memory camp trip does not survive the handoff. On the destination the party is standing in the camp zone. The next head-out there is a local camp: `findCamps` can see the mobs, and they walk to a spot.

**Leader-away.** The leave timer still starts only when the leader's zone is not loaded here and `returnUntil` is unset. A camp arrival (`arrivedAt` within `kLeaderAway`, 60 s, in a listed camp zone) does not clear that clock and does not let the leave fire during the window, so a leader who is really gone leaves at 60 s. A leader who zones alone still logs `bots: <name> leaves the party: leader is on another map`.

`zoneReach` (`bot_route.cpp:4410`, declared `bot_route.h:31`) is one breadth-first search per source zone, capped at 16 hops, cached for the process. Empty zone-line files are loaded quietly so the search does not log "has no zone lines".

## Single-process guarantee

Freetail live is one `xi_map`, so `splitMode()` is false and `zoneLocal` is true for every zone. `bestRemoteCamp` returns empty. `pickPartyCamp` and `pickTableCamp` keep the loaded-camp choice they have today. `routeToZone` is not started for a camp. The zone-line, warp, and Home Point intercepts require `splitMode()` and a goal that is not local. `noteRemoteParty` returns immediately. The leader-away block still requires `splitMode()`.

## B2 check this makes possible

`SPL_PLAN.md` section 4.2. A party in San d'Oria whose average is 20–25, so Valkurm is out of range and Jugner 104 is the camp. Map B (port 54232) is the source. Map A (port 54230) is the destination.

| Step | Log | Process |
| --- | --- | --- |
| Source publishes, after the character is destroyed | `bots: <name> handed to map 54230 (zone 104)` | B, `bot_module.cpp:3887` |
| Destination claims and logs in | `bots: <name> arrived from map 54232 (zone 104)` | A, `bot_module.cpp:3906` |
| Then the usual login line | `bots: <name> logged in (<n> online)` | A |

Every member, including the leader, gets that pair within a few seconds. The 3 s poll is the arrival delay. Nobody logs `leaves the party: leader is on another map` for this crossing. The new lines around that pair are `bots: party <leader> heads to remote camp 104 (map 54230)` on B, and `bots: party <leader> arrived at 104 (<n>/<m> members, partyid <id>)` on A as members land.

Before anyone moves, record `partyid`:

```sql
SELECT c.charname, p.charid, p.partyid, s.server_port
FROM accounts_parties p
JOIN chars c ON c.charid = p.charid
LEFT JOIN accounts_sessions s ON s.charid = p.charid
WHERE p.partyid = <partyid>
ORDER BY p.charid;
```

After every `arrived` line, the same query returns the same `partyid` for every charid, one `accounts_sessions` row each, `server_port` 54230. `pos_zone` is 104. `handoff_zone` is 0. `owner_port` is 54230.

```sql
SELECT b.name, b.owner_port, b.handoff_zone, b.handoff_from, c.pos_zone, s.server_port
FROM bot_pool b
JOIN chars c ON c.charid = b.charid
LEFT JOIN accounts_sessions s ON s.charid = b.charid
WHERE b.charid IN (<member charids>);
```

The double-session query from `SPL_PLAN.md` section 2.4 stays empty through the crossing.

## Review fixes

- `bot_route.cpp` camp handoff: fixed. Before `queueHandoff`, the walk now hits the same event, harem, bazaar, zone-pass, move-swap, and zone-loop guards `travel()` uses. A priced bazaar ends the walk and `travel()` publishes the row once the prices are cleared.
- `bot_ai.cpp` `pickPartyCamp`: fixed. An open local camp whose zone has no table row still counts as covering, so a remote camp does not replace the camp next door. A listed row still has to contain the level.
- `bot_ai.cpp` camp walk: fixed. `routeToZone` runs only when `moveMissionsOn()` is on. Otherwise the party calls `travel()`, the same way a party meet does.
- `bot_route.cpp` ferry and dungeon exit: fixed. A camp trip hands off at the dock, on a voyage, or at the exit when that hop enters another map, instead of taking the script's zone change.
- `bot_ai.cpp` `bestRemoteCamp`: fixed. Outings already headed at that remote zone sort ahead of the hop score, and two scores within one hop of each other are picked at random.
- `bot_route.cpp` `travelHop`: fixed (pre-existing). Every trip name is mapped to a string literal before `travel()` stores it on the zone-loop hop, so erasing the walk does not free the pointer the log reads.
- `bot_ai.cpp` `pickTableCamp`: fixed. A remote row is used only when no local row's band contains the level.
- `bot_ai.cpp` `noteRemoteParty`: fixed. The arrival log is keyed by party and zone, resets when the count drops, and expires after 30 minutes, so a second landing prints the line again.
- `bot_ai.cpp` leader-away: fixed. The 60 s clock starts during the camp-arrival window and that window no longer clears it, so a leader who is really gone leaves at 60 s.
- `bot_route.cpp` home point and warp spell: fixed. The crystal charges its gil, then the bot hands off. The warp spell is cast and its teleport effect is dropped, then the bot hands off. Neither shortcut is free or instant.
