# Job BM notes

Build: BUILD OK (`/home/cocien/src/grok-logs/build-lsb-bots-job-bm.log`), 33 bot objects, tree `server-grokbuild`. No new setting. No server patch. Not committed.

## Counts before (map-server.log since 2026-11-30 01:08)

Log is the live WSL file on the test host, `/home/lsb/freetail/log/map-server.log`. Cutoff matches the map init just before 01:08.

Escapes (`route out of … (no line to the goal)`): **353**.

Standing zone: Lower Jeuno 330, South Gustaberg 7, North Gustaberg 5, Bastok Markets 3, East Ronfaure 2, West Ronfaure 2, Windurst Woods 1, King Ranperre's Tomb 1, Bostaunieux Oubliette 1, Northern San d'Oria 1.

The "toward" zone in that line is the exit the escape picked, not the goal. Toward: Rolanberry Fields 330, Bastok Markets 4, South Gustaberg 3, East Ronfaure 3, Port Bastok 2, Bastok Mines 2, Metalworks 2, West Ronfaure 2, and one each of North Gustaberg, East Sarutabaruta, Chateau d'Oraguille, Konschtat Highlands, Port San d'Oria.

Those 353 are shop trips the bot cannot board. The line just before the escape is a shop at Khifo Ryuhkowa or Toji Mumosulah in Kazham, or Dwago in Aht Urhgan Whitegate. The follow-up is `route failed (shop): needs kazham airship pass` (229) or `needs boarding permit` (89), plus a few that logged out or hit "too long" / "no progress" on the same trip before the pass line. Bastok Markets is not a missing edge in this window. The Jeuno and Gustaberg lines are the nearest exit (`installEscape`), and the bot is sent back and escapes again on the next shop.

Zone-pair loops (same bot, same unordered pair, the next walk's from-zone is this walk's to-zone, 3 or more crossings inside some one-hour window): **431** bot-pair cases, 316 bots, 15 pairs. Top pairs by bots who looped: Lower Jeuno ↔ Rolanberry Fields 180, Batallia Downs ↔ Upper Jeuno 76, Meriphataud Mountains ↔ Sauromugue Champaign 67, Rolanberry Fields ↔ Sauromugue Champaign 36, Batallia Downs ↔ Jugner Forest 30, Jugner Forest ↔ King Ranperre's Tomb 21, East Ronfaure ↔ King Ranperre's Tomb 9, East Ronfaure ↔ West Ronfaure 3, Bastok Markets ↔ South Gustaberg 3, and one each of the remaining field and city pairs. The 5-in-30s zone-loop log fired once (Bordok). Cyrha's older Waters / Port Windurst ↔ Jeuno loop is not in this window.

A sampled field loop (Jesissa, 11/30 02:04–02:14) is not an escape: solo toward West Ronfaure, homepoint to Upper Jeuno, walk out to Batallia, walk toward Jugner, `route failed (solo): no progress`, then a new trip back through the same lines and `walk fallback instant`. The road curves, so straight-line distance to the line does not improve.

## Causes

1. `installEscape` (`bot_route.cpp:4482`) runs when `resume` returns `PlanResult::None` (`bot_route.cpp:7038`). Kazham needs `AirshipPassForKazham` and Whitegate needs `BoardingPermit` (`shipGapReason`, `bot_route.cpp` just above `shipGapBlock` at 3836). With neither, and no outpost, ferry, or warp the bot actually has, the search has no hop. The escape walks the nearest line (Lower Jeuno `z6t0` into Rolanberry, Gustaberg back into Bastok). The goal is still there, so the next shop does it again.

2. `progressStalled` (`bot_route.cpp:3406`) and `guardWalk` (`bot_move.cpp:644`) treated "not closer in a straight line" as stuck. On Batallia, Rolanberry, Jugner, and the other field roads the bot is still walking. The trip fails, the next activity walks back through the same pair, and the hour fills up with crossings.

3. `partyRoutes` / `zoneReach` (`bot_ai.cpp:1877`, `bot_route.cpp` `zoneReach`) are zone lines only. A ship gap looks like "no zone line", and follow, camp, party, recruit, and starter then `travel()` before `routeToZone`. That is a teleport onto the other continent. An Elshimo outpost, the Whitegate → Mhaura ferry (ticket or 100 gil, no boarding permit), or a registered home point never gets asked.

## What changed

`bot_route.cpp` / `bot_route.h`

- After the search returns no hop (`bot_route.cpp:7042` and the empty-hop check just below), a missing pass, permit, or ferry fare calls `dropShipGap` (`bot_route.cpp:3910`) instead of `installEscape`. Warps, rides, and services stay in the search, so a real crossing is still taken.
- Free errands, missions, citizens, hourglasses, bags, starters, recruits, and home return `Failed` once (`route failed (…): needs …`). Shop and the other free callers already stop on that. Camp, follow, `pfollow`, and party stand (`shipStandTrip`, `bot_route.cpp:3853`) with `Walk::shipHold` so follow does not treat the stand as a stall and `travel()`.
- The denial is remembered per character for three minutes (`gShipDrop`). It is dropped on logout (`clearHopDeny`), when the trip ends (`dropRoute`), when the three minutes are up, and when the bot can board. A later tick does not plan the same miss again. A hop list that the search already accepted is not thrown out.
- `routeStepping` (`bot_route.cpp:6445`) is true during `shipHold` and while a search is still in hand, so the follow stall clock does not `travel()` a walk that is planning or standing on purpose.
- `progressStalled` resets its clock after 5 yalms of real movement (`bot_route.cpp:3428`), not only when the straight-line distance to the line improves. The supply stall does the same.

`bot_move.cpp`

- `guardWalk` keeps where the window started (`footAt`, `bot_move.cpp:221`). If straight-line gain is under 2 yalms but the bot has moved 5 (`bot_move.cpp:647`), the window restarts. A bot who is actually standing still still gets one repath and then the stuck give-up.

`bot_ai.cpp` / `bot_module.cpp`

- Where a missing zone line used to `travel()` (follow, camp, party meet, recruit, starter, sage home), a non-empty `shipDenied` calls `routeToZone` instead. The search can still use an outpost, a ferry, or a warp. If nothing crosses, camp and follow stand, and the other errands fail and stop. They are not placed on the other continent.

Same-continent "no zone line" still escapes through the nearest exit. That path was not the 353.

## Log lines after install

These should stop for Kazham and Whitegate shops:

- `bots: NAME route out of ZONE toward ZONE (no line to the goal)`

These should appear once per attempt, then the shop stops:

- `bots: NAME route failed (shop): needs kazham airship pass`
- `bots: NAME route failed (shop): needs boarding permit`
- `bots: NAME route failed (shop): needs ferry ticket`
- `bots: NAME stops shopping: no path`

`bots: walk data gap FROM -> TO (reason)` can still show, at most once an hour per pair.

Field walks should stop spamming `route failed (solo): no progress` and `walk fallback instant … (stuck|no progress)` while the bot is still moving along a curve. A bot who is not moving should still log `stuck going to` and then the stall.

Follow, camp, and party should not log `walk fallback instant` into Kazham or Whitegate when the pass or permit is missing. A bot who holds an outpost, a ferry fare, or a home point on the far side should still walk that route.

## What could not be verified

The test server was not restarted, and the client was not launched. Mesh gaps near a line (Upper Jeuno `z6s2`, tomb lines) were not probed in game. Whether a bot who owns the Elshimo outpost, the Whitegate ferry fare, or a home point actually takes that hop is code-only. Cyrha's pre-sync29 loop is not in this log, so this change does not claim to have fixed it.

## Self-review

Bugbot, uncommitted diff, twice. Both times it reported findings and the validator removed all of them, so there was nothing left to apply. The first removed finding was the 5-yalm branch in `guardWalk` resetting the strike count. That reset is the point of the branch: the bot is moving, so the stuck ladder starts over. A later stop still gets one repath and then the give-up.

bot-reviewer, first pass, two important findings, both fixed:

- An early pass check ran before the search and rejected outposts, the Whitegate ferry, and warps. The check now runs only after `PlanResult::None`.
- The quiet repeat returned `Failed` without refreshing the stand, so follow teleported once the 60s hold ended. Camp, follow, `pfollow`, and party now keep the walk and stand. The denial map is erased on logout, on trip end, when the bot can board, and after three minutes.

bot-reviewer, second pass. The stand-versus-fail split held. Four important leftovers, all fixed before the last BUILD OK:

- A leader camp on this process with no zone line still `travel()`d (`bot_ai.cpp`, the `else` of `partyRoutes` for the camp). It now routes, and a real failure drops the camp.
- A follow whose search was still pending was not `routeStepping`, so the stall clock `travel()`d, and the non-party `Failed` branch did too. `routeStepping` counts an open search, and a ship block does not take either `travel`.
- Recruit with party movement off and a missing pass neither routed nor failed. It now calls `routeToZone` and backs off on `Failed`.
- Sage home `travel()`d to Jeuno on `Failed`. It does not, when the reason is a missing pass.

Also cleared the stall clock when a ship gap is recorded, so an old hop's timestamp cannot instant-hop the retry.

No third review after that last edit. The last build is the one that includes it.
