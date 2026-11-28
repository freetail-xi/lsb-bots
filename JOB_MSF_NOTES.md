# JOB_MSF notes

Conflicts were resolved in place and staged. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched. This tree was not compiled.

`closedTrip` is the one list. It is a citizen trip, a party label (`pfollow`, `camp`, `recruit`, `starter`, and `party` only while `MOVE_PARTY` is on), or a free-time label (`moveFreeLabel`). `partyClosed` is that list without the citizen trip. The 60s hold uses `partyClosed`. The instant hop uses `closedTrip`. `routeFree` still calls `endRoute` on `Arrived` and `Failed`, so a free-time failure does not sit out that hold. The errand's own give-up still runs on that tick.

A remote camp still hands off on the `camp` trip. `MOVE_PARTY` walks the lines to that handoff without `MOVE_MISSIONS`. A failed remote walk still calls `travel()`, which queues the handoff. A local camp with `MOVE_PARTY` on does not: a failed leader walk ends the head-out and waits `moveEvery()`.

## Hunks

1. `settings/bots.lua.example` fresh-start comment: the forced move keys are `MOVE_TOUCH`, `MOVE_WARPS`, `MOVE_SHIPS`, `MOVE_SERVICES`, `MOVE_FREE`, and `MOVE_PARTY`, then `ENDGAME_WAKE` and `CROWD`. The following sentence still says `NATURAL_MAGIC` is forced on.
2. `settings/bots.lua.example` after `MOVE_SHIPS`: `MOVE_SERVICES`, `MOVE_FREE`, and `MOVE_PARTY`, each once, with its own comment.
3. `bots.h` switches: `moveServicesOn()`, `moveFreeOn()`, `moveFreeLabel()`, then `movePartyOn()`. `FRESH_START` forces each of them. `moveFreeLabel` is unchanged.
4. `bots.h` `routeActive`: the comment names `MOVE_MISSIONS / TOUCH / WARPS / FREE / PARTY`. `routeWalking` and `routeClosedHeld` follow it. Those two are the party-walk queries.
5. `bot_route.cpp` file header: the free-time sentence and the party sentences are both there. A free-time errand does not take the instant hop. A party trip does not either, and `party` only while `MOVE_PARTY` is on. `MOVE_MISSIONS` alone still falls back to `travel()`.
6. `bot_route.cpp` `doFallback`, rest of the trip (`fb.rest` or three failures): `closedTrip`. A citizen, party, or free-time trip fails with `no path`. The paid warp below that check is still a real menu or spell, and it is still offered to every other trip. Mount and outpost edges are not in this hunk.
7. `bot_route.cpp` `doFallback`, the instant hop after a nearer warp was refused: the same `closedTrip` check. A closed trip fails with the caller's reason. Anyone else still takes one instant hop.
8. `bot_route.cpp` `routeToZone`, the rest flag already set: the same `closedTrip` check. A closed trip fails. Anyone else still takes the rest-of-trip hop when `goalAt` is set.
9. `bot_ai.cpp` leader-away: a fight sets `walkFight` only while `MOVE_PARTY` is on, and the switch off still runs the timer. A camp arrival (`arrivedAt` inside `kLeaderAway`, in a listed camp) starts the clock if it is empty and does not clear it, does not chase, and does not leave. After that window the party walk runs: `pfollow` toward the saved zone, two failures leave, the closed hold does not count, and a stand with nothing in hand still leaves at 60s. The switch off is that same 60s leave.
10. `bot_ai.cpp` camp return, the fork: `remoteCamp` is `splitMode()` and a camp this process does not run. `walkRemote` calls `routeToZone` with `"camp"` when `MOVE_MISSIONS` or `MOVE_PARTY` is on, and `travel()` when both are off. A failed remote walk ends the route and calls `travel()`, which queues the handoff. With `MOVE_PARTY` on and both zones walkable, the party walk below runs. Otherwise the old branch runs.
11. `bot_ai.cpp` camp return, the party walk: a fight (`walkYield`) does not return, so the tick reaches the fight. A member in the leader's zone follows. A member whose leader is in another local zone `pfollow`s that zone, and a camp list of their own is ended first. A member whose next zone is not local calls `walkRemote`, so the handoff is the camp trip and not a zone line at the gate. The leader of a remote camp calls `walkRemote`. The leader of a local camp calls `routeToZone` with `"camp"`, and a failure ends the head-out, sets `nextHeadOut` to `moveEvery()`, and does not call `travel()`.
12. `bot_ai.cpp` camp return, the switch-off tail: the leader `walkRemote`s a remote camp and `travel()`s a local one. A live leader in the camp zone or in this zone is followed. Any other member of a remote camp `walkRemote`s. Anyone else clears the path. This branch returns. The party-walk fight skip does not.

## Also checked, not a conflict hunk

`tripLiteral` maps every stored label to a string literal. `pfollow` is `"follow"`, so the follow-only zone hold still lets that walk through. `camp`, `recruit`, `starter`, `party`, and `citizen` keep their own literals. The free-time labels (`prey`, `roam`, `solo`, `seeking`, `farm`, `gather`, `fish`, `craft`, `shop`, `bazaar`, `auction`, `dynamis`, `idle`) do too. The duplicate `camp` arm is gone. `travelHop` and `walkCaller` already went through `tripLiteral`. The three `noteMoveSwap` calls that passed `tripWhat.c_str()` now pass `tripLiteral` as well, so the swap group still sees `prey` or `recruit` and the pointer is not the walk string.

`bot_route.h` says party callers and free-time labels do not finish the rest of the trip with `travel()`.

MV6's rental, outpost, mount, and supply edges are unchanged. `considerServices` still runs only while `MOVE_SERVICES` is on. A mounted line into a zone without `ZoneMisc::Mount` is still refused. Dismount on arrival, expiry, and a no-mount line is still there.

MV4 does not walk the bot list, the recruit rows, the invite names, or the real players in a zone. `remoteLeaderZone` reads one `chars.pos_zone` row by char id and keeps it for 10 seconds, or 5 when the saved zone is 0 or this zone. That leader is not on this process, so the per-tick real-player list would not contain them. Nothing added here pushes an invite or writes a recruit row, so there is no new `noteInvitesChanged` or `noteRecruitChanged` call. The calls already in `bot_ai.cpp`, `bot_module.cpp`, `bot_chat.cpp`, `bot_eg.cpp`, and `bot_harem.cpp` are unchanged.

`bot_module.cpp` was already merged. The starter walk is the one from MV4: zone lines, then the last yards, with the hop-cap hold and the job remembered on that hold. It does not edit recruits or invites.
