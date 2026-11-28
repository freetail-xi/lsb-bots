# Job MV4 notes

Stage 4 only. With `MOVE_PARTY` on, a party follows its leader across zone lines, a recruit walks to the party zone, the leader walks a camp head-out and a wipe return while members follow, a split-map member crosses on a zone line, a party gathering walks, and a starter yank walks to the nation's starter zone. `travel()` is what runs when the switch is off. Sky, Sea, Dynamis, and the 50-yalm regroup stay on the old path.

`MOVE_PARTY` defaults to false (`settings/bots.lua.example:267`, `bots.h:1253-1259`). `FRESH_START` forces it on. It does not need `MISSIONS` or `MOVE_MISSIONS`. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## What changed

- `bots.h:1253-1259` `movePartyOn` reads `bots.MOVE_PARTY` with `settingOr`. Missing or false stays off unless `FRESH_START` is on.
- `bot_ai.cpp` `follow`. Another zone calls `routeToZone` with `pfollow` when the switch is on and neither zone is Sky, Sea, or Dynamis. `refuseEvent` still returns first. A failed route stands. It does not call `travel()`. Either zone in those three still uses `travel()`.
- `bot_ai.cpp:1672-1680` same zone, further than 50 yalms: `WarpTo` is unchanged.
- `bot_ai.cpp` a real player's party uses the same walk when `MOVE_PARTY` is on and neither zone is Sky, Sea, or Dynamis. `MOVE_MISSIONS` alone still uses the old `follow` trip, including its instant fallback. Both on, the party rule wins and a failure does not `travel()`.
- `bot_ai.cpp` the recruit yank walks to `rec->zone`. Sky, Sea, and Dynamis still `travel()`. A failed walk waits `MOVE_HOP_MINUTES` before it tries again. The switch off keeps `travel()` and still skips a camp this process does not run.
- `bot_ai.cpp` the camp head-out and the wipe return. The leader walks to `returnCamp` when neither zone is Sky, Sea, or Dynamis. A member `pfollow`s that leader through every walkable zone on the way, and follows while they share a zone. When the leader has left this process, the member walks toward the leader's saved zone, or toward the camp when that camp is not local. A member does not walk a camp route of their own. Otherwise they `travel()`. One failure clears that return and waits `CAMP_MOVE_CHECK_SECONDS` (`moveEvery`) before the next camp look. The 10-minute `kReturnCap` still ends the return, and that drop still clears the walk. A mob already on the bot or its party skips the walk for that tick.
- `bot_ai.cpp` a leader this process cannot see. A different saved zone is kept for 10 seconds. The same zone, or 0, is kept for 5 seconds. Stale rows are dropped on a sweep, not on every call. The member walks toward a different zone when it is a normal zone on another map. They do not `travel()` to the coordinates. A live search or hop list (`routeWalking`) stays in the party. The 60-second closed-trip hold does not count toward leaving, so one failed route is retried. A second failure leaves. A stand with nothing in hand, outside that hold, still leaves after 60 seconds. The switch off still leaves after 60 seconds. A mob already on the bot or its party skips the walk for that tick.
- `bot_module.cpp` the starter yank walks. The line is `bots: <name> walks toward <zone> to level (level N)`. The zone line ends the route. The bot then walks to within 5 yalms of the levelling spot, and that drops the flag. An in-zone walk that makes no progress for the fallback window (60 seconds when that window is 0) drops the flag too. A failed walk does not start again until `MOVE_HOP_MINUTES` has passed. The switch off still logs `goes to` and calls `travel()`.
- `bot_ai.cpp` party gathering (`onPartyMeet`) walks when `MOVE_PARTY` is on and both zones are ordinary. A failed `party` route stands for 60 seconds and does not call `travel()`. Three failures clear the meet, and `setPartyMeet` will not set it again until `MOVE_HOP_MINUTES` has passed. Sky, Sea, and Dynamis call `travel()`. `MOVE_MISSIONS` alone is not a closed trip: a failed walk falls back to `travel()`. Both switches off still calls `travel()`. A mob already on the bot skips the walk for that tick.

Sky or Sea with that switch on still uses `travel()` inside `follow`. Dynamis still goes through `followOrDynamis` and the markings. A mission with `MOVE_MISSIONS` off still uses `travel()` in the mission runner. This stage does not call it for a party errand.

## Each member plans

There is no shared party hop list. `pfollow` and `camp` each call `routeToZone`, the same way a mission walk does. A member starts a search when its goal zone changes, and not again for 10 seconds. `MOVE_PLANS_PER_TICK` and `MOVE_PLAN_MS` still cap how many searches a tick may run. A member who does not get a slot stands until the next tick. Recruit and starter were already one walk per bot.

There is no `party route to` line. Each member logs `walks to zone line` for its own hops.

## Failure

`pfollow`, `camp`, `recruit`, and `starter` are closed trips (`bot_route.cpp`). `party` is a closed trip only while `MOVE_PARTY` is on. `doFallback` and the rest-of-trip hop do not call `travel()` for a closed trip (`bot_route.cpp:3392`, `:3432`, `:4653`). A Home Point or Survival Guide is still offered when `MOVE_WARPS` is on, because that is the planner's paid edge, and the script takes the gil. With `MOVE_PARTY` alone, `MOVE_WARPS` is off, so a miss has no warp.

The log is `bots: <name> route failed: <reason>` (`bot_route.cpp:544`). The bot stands for 60 seconds (`kPartyRetry`, `bot_route.cpp:480`), the same length as the zone-loop hold, and does not search every tick. Follow tries again after that. A camp stays in the zone it is in and lets the next camp check pick one here. A second plan that starts on the hop that just failed logs `same hop` and gives up.

Dying still sends `HomepointMenu`. The return clock is not extended. After the homepoint, a camp return calls the planner again and still stops at `kReturnCap`. The hop cap is `MOVE_HOP_MINUTES` (default 30). The return clock is 10 minutes, so it is the one that idles them first.

## Split map

The walk uses the zone line. `tryCross` writes the line's landing, the same fields a client's map rectangle writes. When that destination is not on this process, the walk is dropped (`bot_route.cpp:5111-5114`) and the next map plans from the arrival. The pending zone is handed off with that landing (`bot_module.cpp:1648-1651`), not with `queueHandoff` of the camp coordinates (`bot_ai.cpp:9783`, which is `travel()`). A line the destination process does not run is refused as closed, or the bot is left in the last zone this walk entered. It does not `travel()`.

## Key off

`movePartyOn` is false when the key is missing or false and `FRESH_START` is off. `follow` calls `travel()`. The recruit yank and the camp return call `travel()`. The starter yank logs `goes to` and calls `travel()`. A leader on another map is left after 60 seconds. A party gather with `MOVE_MISSIONS` on still falls back to `travel()` when the walk fails. No `party route` line is written.

## How to test alone

`MOVE_PARTY` on, `MOVE_MISSIONS` off, `FRESH_START` off. One bot party in a city, not already in a fight, with the leader about to take a zone line (a full party heading to camp is enough). Ddd stays logged in, is not in that party, and does not stand on the line.

- The log shows `walks to zone line` for a member while the leader is in another walkable zone, including a zone between town and the camp. While they still share a zone, the member follows and does not log a route of its own. The member does not log a `camp` route.
- A second member logs its own `walks to zone line` for that follow.
- `bots: <name> zone loop` stays absent for that head-out.
- A key bot on a mission, with `MOVE_MISSIONS` off, still changes zone without `walks to zone line`.
- `MOVE_PARTY` off: the same head-out does not log `party route` or `walks toward`.

Starter, alone: `SOLO_BELOW` above the bot's level, the bot outside a starter area, `MOVE_PARTY` on. The log is `walks toward`, then later `walks to zone line`. It is not `goes to`.

## Not confirmed

- This tree was not compiled, and the client was not launched.
- Each member searches for itself. A second goal change inside 10 seconds keeps the walk already in hand. After that the member searches the new zone, or stands one tick when the plan budget is spent.
- A member who homepoints off its own hops drops that list and searches again from the new zone, still inside the 10-second gap and the plan budget.
- The line handoff is the pending-zone path the mission walks already use. A destination whose port is 0 never reaches `handoff` and does not `travel()`.
- `MOVE_WARPS` on as well can put one Home Point or Survival Guide on a party walk. That menu needs the packets `follow` now forwards. A party walk started with no packet pointer fails that hop instead of taking it.

## Review fixes

- `bot_route.cpp` hop window after arrival: fixed. Reaching the goal retires that list, so the next zone is not stood for the rest of the window. Until someone arrives, a walk already on the old goal keeps it.
- `bot_route.cpp` camp frozen by a follow plan: fixed. Follow and camp are separate lists, so a head-out replaces the leader's own walk instead of standing on the follow window.
- `bot_route.cpp` replan leaves members standing: fixed. `publishParty` sets `plan.from` to the first hop's zone, so a later list is not copied as if it still started in the original zone.
- `bot_ai.cpp` split-map member never leaves: fixed. An unknown, stale, same-zone, or Sky/Sea/Dynamis leader zone runs the 60s away timer. A route that fails does too. A search or a hop list still stays in the party.
- `bot_route.cpp` follower stands with no time limit: fixed. A member waits only while its own party leader has a walk to the same goal. A partner or an alliance leader does not hold them.
- `bot_ai.cpp` walk out of Sky, Sea, or Dynamis: fixed. `follow`, the real-player walk, and the camp return also require the bot's own zone to be walkable. Otherwise they stay on `travel`.
- `bot_ai.cpp` recruit and starter retry forever: fixed. `Failed` holds that yank for `MOVE_HOP_MINUTES`. The starter yank also clears `toStarter` until that timer ends.
- `bot_ai.cpp` recruit into Sky, Sea, or Dynamis does nothing: fixed. That camp uses `travel` when `MOVE_PARTY` is on. A normal camp still walks.
- `bot_route.cpp` a published plan never records a later failure: fixed. The owner or a copier failing that list marks it failed and holds the party for 60s, instead of copying the same hops again.
- `bot_route.cpp` `goalAt` from the wrong zone: fixed. While a walk keeps its old goal, the caller's new spot is not stored.

## Review fixes, round 2

- `bot_ai.cpp` follow and recruit leave the walk behind: fixed. `follow()` ends a `pfollow` route once the bot is in the leader's zone, or in that walk's goal. The recruit block ends a `recruit` route once the bot is in the camp zone.
- `bot_route.cpp` shared plan blocks the next camp: fixed. The shared party plan is gone. Each member searches with `routeToZone`. A new `pfollow` or `camp` search waits until the goal changes and 10 seconds have passed, and a full plan budget waits one tick.
- `bot_ai.cpp` split-map away timer never fires: fixed. A search, a stand, or a failure keeps `leaderAwayAt` and the 60s check runs. Only a zone-line cross clears it.
- `bot_ai.cpp` recruit from Sky, Sea, or Dynamis waits out the hop cap: fixed. The walk also requires the bot's own zone to be walkable. Otherwise it uses `travel()`.
- `bot_route.cpp` one off-route member wipes the shared hops: fixed. There is no shared list. A member off its own hops drops them and searches again from where it stands.
- `bot_module.cpp` starter goal reused after the flag drops: fixed. `starterGoals` is cleared whenever `toStarter` is false, and that starter route is ended.
- `bot_ai.cpp` leader-zone cache holds the member's zone: fixed. A read equal to the member's zone is not stored, so the next tick reads again. A different zone is kept for 10 seconds. Rows not asked about for two minutes are removed.
- `bot_route.cpp` escape hop and fallback warp skip the shared plan: fixed. Those paths stay on that member's own walk. There is no plan to publish. The 10-second gap and the plan budget limit new searches.
- `bot_module.cpp` starter trip stops at the zone line: fixed. Once the zone matches, the route ends and the bot walks to within 5 yalms of `place->pos` before the flag drops.

## Review fixes, round 3

- `bot_ai.cpp` starter walk cleared in an empty zone: fixed. Both idle stands skip `toStarter` and a `starter` route. The earlier stand also calls `PathFind->Clear()`, so the later gate alone would never run.
- `bot_ai.cpp` split-map member leaves while still walking: fixed. `routeWalking()` clears `leaderAwayAt` while a search or a hop list is in hand. Zoning still clears it. A failure, or a stand with nothing in hand, still leaves after 60 seconds. A timer that has already run out still leaves, so the retry search does not wipe it.
- `bot_ai.cpp` remote leader zone read every tick: fixed. A saved zone of 0, or the member's own zone, is kept for 5 seconds. A different zone stays cached for 10 seconds. Rows older than two minutes are dropped on a 30-second sweep, not on every call.
- `bot_route.cpp` one search per member: not a bug. The shared party plan stays dropped. Each member still searches on its own, with the 10-second gap and the plan budget.
- `bot_ai.cpp` members walk to camp on their own: fixed. A member follows the leader (`pfollow` when that leader is in the camp zone, follow while they share a zone). Only the leader walks the camp route, so a failed leader walk cannot leave the members at the line.
- `bot_module.cpp` starter spot inside the zone never gives up: fixed. No 5-yalm gain for the fallback window (60 seconds when `MOVE_FALLBACK_SECONDS` is 0) clears `toStarter`, logs `route failed: no path`, and sets `starterRetry`.
- `bot_ai.cpp` party gathering still teleports: fixed. `onPartyMeet` calls `routeToZone` when `MOVE_PARTY` is on. A failed `party` route is a closed trip: it stands for 60 seconds and does not call `travel()`. `MOVE_MISSIONS` alone no longer teleports on that failure either.
- `bot_ai.cpp` pfollow fallback count survives a failure: fixed. `failRoute` drops `gFallback` for a closed trip. The 60-second hold stays, because that path does not call `endRoute`.
- `bot_ai.cpp` camp retry delay overwritten: fixed. `nextHeadOut` is set to `moveEvery()` after `endHeadOut`, so a member is not pushed out to the leader's outing end.
- `bot_route.cpp` `routeWalking` unused: fixed. The split-map away timer uses it.

## Review fixes, round 4

- `bot_module.cpp` starter walk ends on entering a starting area: fixed. While a starter goal is held, being in a starting area no longer clears `toStarter`. The flag still drops at the spot, or when the walk fails.
- `bot_ai.cpp` walked party trips do not fight back: fixed. A mob on the bot or its party, or a fight already going, skips the camp walk, the in-zone camp walk, and the split-map `pfollow` for that tick. `onPartyMeet` returns before its walk when `underAttack` is set. The empty-zone idle stand does not take the tick a split-map walk just yielded.
- `bot_ai.cpp` split-mode member stranded on a camp head-out: fixed. When the leader is not on this process, the member `pfollow`s the leader's saved zone, or the camp zone when that camp is not local.
- `bot_ai.cpp` `MOVE_MISSIONS` alone stuck on a party gather: fixed. `party` is a closed trip only while `MOVE_PARTY` is on, so the fallback hop is back. A failed walk calls `travel()`. With `MOVE_PARTY` on, three failures clear the meet until `MOVE_HOP_MINUTES` has passed.
- `bot_ai.cpp` party gather in Sky, Sea, or Dynamis walks forever: fixed. The walk requires `partyWalkZone` on both ends. Otherwise `onPartyMeet` calls `travel()`.
- `bot_module.cpp` job change during the starter hold loses the trip: fixed. The hold remembers the job. A different job drops the hold and leaves `toStarter` set. The same job still keeps the flag down until the hold ends.
- `bot_ai.cpp` one failed split-map route leaves the party: fixed. Seconds inside the closed-trip hold do not count, and a search in hand is not thrown out by that timer. The second failure leaves. A stand outside the hold still leaves after 60 seconds.
- `bot_ai.cpp` members do not follow through intermediate zones: fixed. On a head-out, a member `pfollow`s the leader in any walkable zone. `follow()` is only the same-zone case, because it refuses the cross while the camp row is still the field.
- `bot_route.cpp` one plan per party: not a bug. The shared plan stays dropped. Each member still searches on its own.

## Review fixes, round 5

- `bot_module.cpp` starter walk keeps moving through a fight or a follow: fixed. With `MOVE_PARTY` on, that walk skips the tick when the bot is under attack, in a party, or think() already owns the solo hunt (a prey spot, a hunt focus, or a solo activity once the bot is in a starting area). Between those the walk still crosses the zone.
- `bot_ai.cpp` a failed party gather leaves the fallback row when `MOVE_PARTY` is off: fixed. That branch calls `endRoute` before `travel()`, as it used to, so the rest flag does not skip the next walk.
- `bot_ai.cpp` the next party trip stands for the closed hold: fixed. `leaveAway` calls `endRoute` while `MOVE_PARTY` is on, and the switch off still leaves on the old timer. The third meet failure already clears the hold: `clearPartyMeet` calls `endRoute`.
- `bot_ai.cpp` fight skips change the path with `MOVE_PARTY` off: fixed. The camp-spot walk and the leader-away timer use the new fight skip only while `MOVE_PARTY` is on. With it off the timer still starts and the spot is still walked.
- `bot_module.cpp` a failed starter walk never retries: fixed. Gear sets `toStarter` on a town roll that is leveling the support job, or when a weapon buy finishes, not again for a failed walk on this same job. When the hold ends the flag is set back, including in a starting area where having no goal yet would have cancelled the retry.
- `bot_route.cpp` `gMemberSearch` grows without a limit: fixed. `endRoute` sweeps stamps older than the 10-second gap, at most once a gap. A stamp still inside the gap stays, so the next search still waits.
