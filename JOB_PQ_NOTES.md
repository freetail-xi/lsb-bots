## 1. One bot retries a route 80 times an hour

Cause: a hop-cap failure was asked for again inside the hop window. `moveHopMinutes` is 30, so a wall-clock cap can only fire twice an hour. Eighty lines is an immediate `PlanResult::Over` (the estimate is already over the cap) plus a 30 second job/mission wait. `armMissionWait` (`bot_mission.cpp:373`) set that wait for a job, limit break, or subjob. The trip label is `mission`, which is not a closed trip, so the 60 second party hold never applied, and `endRoute` (`bot_route.cpp:5945`) clears that hold anyway. About 15 seconds of search plus 30 seconds of wait is one failure every 45 seconds, which is Sasanopo's 80, almost all `over the hop cap`. Edard (15), Kazuno (14), and Zakoh (13) are the same re-ask with a slower search under the shared plan budget. Follow, camp, the real-leader walk, and the chocobo-licence walk called `routeToZone` again on the next tick.

Fix: `failRoute` (`bot_route.cpp:595`) records that character and goal until `now + moveHopMinutes`. `endRoute` does not clear it. `routeToZone` (`bot_route.cpp:6345`) returns `Failed` with no second search and no second log while that record is live. `goTo` (`bot_mission.cpp:1486`) stores that expiry on `missionNext`, `jobNext`, and `subjobNext` before the stop, and `armMissionWait` will not pull a longer clock back to 30 seconds. Follow (`bot_ai.cpp:1688`), the real-leader walk (`bot_ai.cpp:12941`), camp (`bot_ai.cpp:15194`), a free-time spot (`bot_ai.cpp:5559`), Dynamis (`bot_ai.cpp:8317`), and the licence walk to Upper Jeuno (`bot_mission.cpp:8200`) do not ask again inside the window. A party meet gives that town up until the same expiry (`bot_ai.cpp:13069`).

Log lines: one `bots: <name> route failed: over the hop cap` per goal per hop window, then `bots: <name> job quest stopped: no path` and `bots: <name> backoff <hop window seconds> seconds before this mission step`. The same goal does not log again until that window ends.

## 2. Citizens still choose unreachable cities

Cause: `canVisit` offered a static land-neighbour list. That list includes Jeuno with Bastok, San d'Oria, and Windurst, and Bastok with San d'Oria, Jeuno, and Selbina. Those roads need no pass. The walker then refused them (no zone line, or a walk over the hop cap). Every refusal was stored as `no path` (`bot_citizen.cpp:873`), which is the 4 `turns back (no path)` lines: Cuthbert and Ermengarde from Jeuno, Dieudonne from Bastok. The 3 visits were the pairs the planner could finish. `zoneReach` is a 16-hop line count and does not apply the minute cap.

Fix: `onFootWithinCap` (`bot_route.cpp:5918`, built in `footReach` at `bot_route.cpp:5834`) is the zone-line walk at the default speed, stopped at `moveHopMinutes`, cached per home city and the current cap. `canVisit` (`bot_citizen.cpp:586`) offers a listed home's town only when that cache says the walk fits. Ship and pass towns stay on the checks below that, which already follow `MOVE_SHIPS`.

Log lines: a visit only to a city the cache marks reachable. No `bots: <name> (citizen) turns back from <city> (no path)` for a city that was offered.

## 3. Famiglia still recruits nobody

Cause: the leader in Windurst Woods can be seeded. `formParties` (`bot_module.cpp:3173`) then drops the pick when `groupedWith` is true. With the leader's `PParty` null, any `accounts_parties` row counted as membership (`bot_ai.cpp:10768`, the branch that used to return true immediately). `invite` (`bot_ai.cpp:606`) returned before `solicit` when the leader's own row was leftover. The invitee declined for the same row (`bot_ai.cpp:14178`). `partyGapOpen` is 2 seconds and none of those checks consulted it, so a row ReloadParty never attached blocked the hour. Famiglia is the cohort that formed, broke, and zoned, which is how that row gets left behind. A live party still has `PParty` set, so this does not touch one.

Fix: `releaseStaleParty` (`bot_ai.cpp:10904`) deletes `accounts_parties` for that char id only when the character is loaded, not zoning, `PParty` is null, and the 2 second gap has closed. `groupedWith`, `invite`, and the accept path call it, so the first Woods invite can be queued and accepted.

Log lines: `bots: <name> drops a leftover party row`, then `bots: <leader> recruiting (band <lo>-<hi>) in zone Windurst Woods`, then `bots: <name> joins <leader>'s party (from zone Windurst Woods)`.

## 4. Rides: 8 planned, 1 boarded, 0 misses

Cause: a ride is counted in `gRidesPlanned` when the hop chain is installed (`bot_route.cpp:715`). The miss line (`bot_route.cpp:4697`) runs only after the bot is already `Waiting` and the boarding window passes. The other seven never got there. The wall-clock hop cap exempted the ride hop itself (`onService`) and still cancelled the walk to the dock, so the boat was counted and never boarded. A goal change replaced the walk with no line (`bot_route.cpp:6376` is where that replace now logs). `dropPaidPlan` (`bot_route.cpp:3251`) cleared the chain on a dock-walk failure, a missing seller, or standing in the wrong zone, and did not log a miss.

Fix: the wall-clock cap does not cancel a walk that still has a ride hop ahead (`bot_route.cpp:6490`). Stuck and no-progress still give the walk up. A counted ride that is abandoned before boarding logs the reason: `plan replaced`, `over the hop cap`, `could not reach the dock` (`bot_route.cpp:4370`), `not at the dock`, or `plan dropped`.

Log lines: `bots: <name> drops the <ride> (<reason>)` when a counted ride is abandoned, the existing `bots: <name> missed the <ride> (<reason>)` once they are waiting and the window passes, and `bots: <name> boards the <ride> toward <zone>` when they board. The hourly `bots: rides: N planned, M boarded` should move M toward N. A dock approach that used to die as `route failed: over the hop cap` keeps walking to the ship.

## 5. Chocobo's Wounds accepted, no licence

Cause: the era module (`modules/era/lua/quests/jeuno/chocobos_wounds.lua:15`, loaded pre-SOA) replaces the stock 45 second gap with `VanadielUniqueDay()`. The trade is refused with event 73 while `Timer >= VanadielUniqueDay()` (`chocobos_wounds.lua:25`). One Vana'diel day is 3456 earth seconds, about 58 real minutes. Feeds are events 57, 58, 99, 59, 60, then 64, and 64 is the licence. The timer is written after each of the first five, so five day changes sit between the accept and the licence, about 4.8 real hours if they feed as soon as each day opens. An hour cannot reach event 64. This is the era module's Vana'diel day, not a calendar day. The stock script's 45 second timer would finish inside the hour. The bot compared that day number to unix time (`kTimerWait`, and the licence stand at the old `Timer > now` check), so the day number never looked like a wait and the bot retraded into event 73.

Fix: `woundsWaiting` (`bot_mission.cpp:5022`) treats a value above 100000000 as unix time and a smaller value as a Vana'diel day. The feed steps (`bot_mission.cpp:5192`), the licence hold (`bot_mission.cpp:6028`), and the stand at the chocobo (`bot_mission.cpp:8196`) use it. They wait the day out instead of retrading. The licence is still several hours away.

Log lines: the three accepts (Adanne, Fatah, Mamaroto) and at most a `wounds feed` when a Vana'diel day opens inside the hour. No `bots: <name> earns a chocobo licence`, no `bots: <name> rents a chocobo`, and no outpost teleport from these three in that hour.

## Review fixes

- `bot_route.cpp` hop deny (`failRoute`): fixed. The deny is written only for an up-front `PlanResult::Over`, keyed by character, start zone, and goal. A wall-clock cap mid-trip ends that walk and does not deny the goal.
- `bot_ai.cpp` real-leader follow (`walkToRealLeader`): fixed. The hop hold applies only to a closed party walk. Follow, and `MOVE_MISSIONS` with the party switch off, still take `travel()` after a hop-cap failure.
- `bot_ai.cpp` party meet (`onPartyMeet`): fixed. The pre-check that returned with `partyMeet` still set is gone. A hop-cap failure clears the meet, records the give-up, and still travels, because that trip is not closed while `MOVE_PARTY` is off.
- `bot_ai.cpp` `releaseStaleParty` / `groupedWith`: fixed. A row is deleted only for a pool bot, and only when no other member of that party is loaded on this map. A real player's row is never deleted.
- `bot_ai.cpp` leader party id: fixed. Releasing a leader row (`partyid` equals that character) deletes every `accounts_parties` row with that party id, after the live-member check, and refuses while a real player's row still points at it.
- `bot_route.cpp` ride hop cap: fixed. The walk toward a ride that is still ahead has its own hop-cap clock. Boarding and landing restart the trip clock, so the cap does not fire for the walk already done.
- `bot_route.cpp` citizen reach (`footReach`): fixed. The list is the planner's zone-line search (past zones and paired doors included, plus the walk across the home city, and the last fifth of the cap left unoffered), warmed at startup. `canVisit` still requires the old land-neighbour list, so Bastok does not pick Rabao.
- `bot_mission.cpp` `goTo`: fixed. A hop-cap failure extends only that trip's clock (subjob, job, or mission), and the second copy of the block is gone.
- `bot_route.cpp` ride-drop reason (`missHop`): fixed. A failed exit logs `could not reach the exit`. The dock reason is only for a ride hop.
- `bot_route.cpp` `gHopDeny` lifetime: fixed. Logout erases that character's entries, and expired entries are dropped when a route ends.
