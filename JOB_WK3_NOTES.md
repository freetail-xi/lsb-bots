# Job WK3 notes

Worktree only. Not compiled. The game client was not launched. `settings/bots.lua` was not edited. Nothing was committed.

`MOVE_FALLBACK_SECONDS` defaults to 60 (`bots.h:242`, `settings/bots.lua.example:153`). `0` is off: a failed walk still stops the trip. The event retry, the backoff line, the `[S]` exclusion, the cliff stand, the guide skip line, and the party-row guard run either way.

## 1. Walk fallback

**Cause.** A walk that stopped gaining ground, or a route that failed, called `failRoute` (`bots: <name> route failed`) and erased the walk. `goTo` (`bot_mission.cpp:1157`) turns `RouteMove::Failed` into `mission stopped: no path`. The same stop is on the hourglass and bag trips. There was no second try, and no warp or instant hop that kept the trip.

**Fix.** Only while `MOVE_FALLBACK_SECONDS` is greater than 0, and only on a mission, hourglass, or bag walk (`routeToZone` stores the source on the walk, `bot_route.cpp:2938`).

Progress is a flat distance, once a second, per walking bot (`progressStalled`, `bot_route.cpp:2177`). It is checked on the line walk (`bot_route.cpp:3166`) and on the walk up to a warp crystal or guide (`bot_route.cpp:2596`). A 5 yalm gain, or already being within 5 yalms of the hop, resets the clock. Standing inside the 40 yalm cross resets it too (`bot_route.cpp:3099`), so waiting on the line is not a stall. A touch detour clears the clock (`bot_route.cpp:3088`) and is not counted.

When that clock runs out, or the route fails with `no zone line`, `same hop`, `no path`, or `stuck`, `doFallback` (`bot_route.cpp:2409`) keeps the trip:

1. If `MOVE_WARPS` is on, a registered Home Point or Survival Guide in this zone whose landing is the goal, a later hop, or (from a `[S]` zone) any present-day zone (`nearerWarp`, `bot_route.cpp:2249`). The bot walks, talks, and pays through the existing warp hop. `runWarp` sends the stock menu. On landing, the hop list is cleared and the search starts again (`bot_route.cpp:3019`).
2. Otherwise one `travel()` to the next zone on the plan, or to the goal when the plan has no landing (`instantTarget`, `bot_route.cpp:2364`). The source is `mission`, `hourglass`, or `bag`, so the trip gate allows it (`bot_ai.cpp:6533`). `(0, 0)` is still refused (`bot_ai.cpp:6518`).

Each one logs `bots: <name> walk fallback <warp|instant> <from> -> <to> (<reason>, <seconds>s)` (`bot_route.cpp:2438` and `:2455`). That line replaces `route failed` for those reasons. `over the hop cap` is still a real failure (`bot_route.cpp:2970` and `:2986`).

Three fallbacks per trip. The count lives in `gFallback` and survives `dropRoute` when the bot arrives and the trip continues. After the third, the rest of the trip is instant, logged once as `rest of trip` (`bot_route.cpp:2428` and `:2954`). `endRoute` clears the count when the trip ends (`bot_route.cpp:2830`, called from `bot_mission.cpp:329`, `bot_hourglass.cpp:111`, `bot_bags.cpp:244`).

A bot that starts in a `[S]` zone, with the switch on and the goal not in one, takes this fallback immediately (`bot_route.cpp:2964`, reason `past zone`) instead of searching the past map.

## 2. `[S]` zones on a present-day route

**Cause.** Beadeaux `[S]`'s only zone line, `z2k0`, goes to Pashhow Marshlands `[S]`. La Vaule `[S]` and Pashhow `[S]` are the same kind of pocket. The search treated those lines as a way forward, and `installEscape` logged `route out` into the next `[S]` zone. Hanata was left on the `z2k0` snap. A nation mission never needed to enter the past.

**Fix.** A zone slug that ends in `_s` is past (`pastZone`, `bot_route.cpp:322`). Every one of those slugs is a `[S]` zone. The line search skips a past destination unless the goal is past (`bot_route.cpp:718`). So does the next-best and route-out pick (`bot_route.cpp:2734`), and a Home Point, Survival Guide, or Warp spell whose landing is past (`bot_route.cpp:1566`, `:1626`, `:1655`). This runs whenever the planner runs, including when `MOVE_FALLBACK_SECONDS` is 0. With the switch off, a bot already in `[S]` with no present-day exit fails `no zone line` and does not walk deeper into the past.

## 3. Cliff snap (Fumira, North Gustaberg)

**Cause.** North Gustaberg `z2ya` to Dangruf Wadi starts at `[-697.012, 92.175, 311.829]`. That is the point the stuck log printed. The log is the walk target, not the bot's feet. `validPosition` probes 1 yalm of height (`detour_navmesh.cpp:71` and `:488`), so the cliff-top origin counts as on the mesh. `lineMeshPoint` then returned that origin (`bot_route.cpp:2670`). `findClosestValidPoint` looks 60 yalms up and down (`detour_navmesh.cpp:73` and `:497`), which is how a stand ends up on the other floor.

**Fix.** `lineStandPoint` (`bot_route.cpp:2687`) is what the line walker aims at (`bot_route.cpp:3136`). A mesh point more than 8 yalms off the bot's height (`kMeshGap`, `bot_route.cpp:2661`) is rejected. The stand is then the bot's own floor, and only if that point is still within 40 yalms flat of the real origin. The cross still uses the real origin and the 40 yalm check. If the floor is not in range, the line is unreachable and the next line, or the fallback, runs. `snapPoint` in `bot_move.cpp` is unchanged.

## 4. `event not started` never retried

**Cause.** `talkAt` and `walkRank` started the 30 second timer while the bot was still zoning or still outside 6 yalms, then called `eventMissed` without sending a talk. Two of those burned `talkTries`. The third miss was `mission stopped: event not started`, and nothing had logged a wait or a retry. `retarget` also kept `talkTries`, so a later step could stop on the first miss.

**Fix.** While `MOVE_MISSIONS` is on, zoning logs `waits to talk (zone)` once and does not start the timer (`bot_mission.cpp:2316`, and the rank talk at `:4022`). Out of talk range logs `waits to talk (range)` once and walks in (`bot_mission.cpp:2330`, `:4033`). The 30 second timer starts only once the bot is in zone and not simply out of range. `eventMissed` (`bot_mission.cpp:2250`) logs `retries talk (1)` and `retries talk (2)`, clears the looked-up NPC, and tries again. The third miss still stops with `event not started`. `retarget` clears the tries and the wait line (`bot_mission.cpp:1304`). Quiet steps, crystals, and rocks still retry without counting.

## 5. Backoff line

**Cause.** The only line was `waits N minutes`, and only for a failed Walk, Farm, or Bcnm while `MOVE_MISSIONS` was on, and not for rank, Follow, or a job quest. `backoff()` itself, the 30 second yield, logged nothing. A stop on a rank trip or a follow (`shadowCircle` / `goTo` while the act is Follow) never printed, so a grep for `backoff` was empty. Trips staying near 8 in half an hour was the walks plus that short gap, not the 5/10/20/40 minute schedule.

**Fix.** Every wait now says `backoff`. The long schedule is unchanged and logs `backoff N minutes before this mission step` (`bot_mission.cpp:371`). Rank, Follow, a job quest, and a switch that is off keep the short gap and log `backoff N seconds` (`bot_mission.cpp:342` and `:351`). `backoff()` logs the seconds line too (`bot_mission.cpp:385`).

## 6. Survival guide skip was silent

**Cause.** `missGuide` inserted the zone into `gGuideMiss` and returned. `chooseTouch` and `considerWarps` already skipped it. Nothing logged, so a stuck guide looked like zero skips.

**Fix.** The first time a zone is skipped, `missGuide` logs `bots: <name> skips survival guide in <zone>` (`bot_route.cpp:1886`). One stuck `guardWalk` on that guide, or no mesh point inside talk range, is enough. Later hops in that zone do not log again.

## 7. `Duplicate entry` on `accounts_parties`

**Cause.** `charid` is the primary key. `CParty::CParty` inserts the leader (`party.cpp:71`, the `INSERT` in `AddMember` at `party.cpp:632` in zone and `party.cpp:712` out of zone). Accepting a party invite while `PParty` is null (`0x074_group_solicit_res.cpp:115`) creates the inviter's party (`0x074_group_solicit_res.cpp:123`) and then `AddMember`s the invitee (`0x074_group_solicit_res.cpp:136`). `PopMember` drops the pointer and leaves the row. `dropZoneLoop` only leaves or disbands when `PParty` is still set (`bot_ai.cpp:7360`), so a drop that already cleared the pointer keeps the row. The next recruit creates a party and the insert hits that row. `groupedWith(self)` returns before the query (`bot_ai.cpp:6610`), so the leader's own leftover row was invisible. The join-request and invite-queue sends already checked `groupedWith` on the target. Alliance invites must not: the target is a party leader and already has a row.

**Fix.** `partyRow` (`bot_ai.cpp:6675`) is any `accounts_parties` row for that character. `invite()` (`bot_ai.cpp:309`) returns without sending when the leader is zoning, the target is already grouped or zoning, or the leader's `PParty` is null and the leader's row is still there (`bot_ai.cpp:318`). Accepting does the same for the invitee and declines (`bot_ai.cpp:8114`). Alliance invites still go through `solicit` with `PartyKind::Alliance`, not `invite()`.
