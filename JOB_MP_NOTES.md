# Job MP notes

The tree was not compiled here, and the game client was not launched.

## Cause

`partyWalkZone` (`bot_ai.cpp`) treated a Wings of the Goddess zone as ordinary ground. Sky, Sea, and Dynamis already took `travel()`. A past zone did not. `pastZone` (`bot_route.cpp`) was already the planner's test: the enum slug ends in `_s` (`sauromugue_champaign_s`, and the rest of the `[S]` set).

A member standing in an `[S]` zone, whose leader was on this process in a present zone, took the MOVE_PARTY walk (`follow()` label `pfollow`, and the same pair test on recruit, camp, party meet, and the real-player follow). `routeToZone` sees "already in `[S]`, goal is not" and calls `doFallback`. A closed party trip does not take the instant hop, so `failRoute` logged `route failed: past zone`, held the walk for 60 seconds, and the next tick started the same walk. That is the hour-long loop (788 of the 1,037 failures). The split-map leader-away path never ran, because the leader's zone was loaded here, so that clock was cleared every tick.

The other failures on that loop were walks the zone lines cannot finish: no line between the pair (ships, a gap), or a plan already over the hop cap. `route failed` did not print `walk.tripWhat`, so the per-label counts were 0. The label was on the walk the whole time.

How they entered `[S]` without an `[S]` errand: pool shop picks did not care that the counter was in the past. The `[S]` city vendors are Geltpix (zone 80), Blingbrix and Silke (87), and Ezura-Romazura and Pelftrix (94) in `bot_shops_data.h`. A shop goal in the past is a past goal, so the planner's "skip `[S]` unless the goal is `[S]`" rule let a survival guide fire. The guide row for Sauromugue Champaign `[S]` is zone 98, menu 93 (`bot_route.cpp` `kGuides`). The log `walks to a survival guide toward Sauromugue Champaign [S]` is that hop. The bot lands in the field, then joins a party from there.

MV6 added chocobo edges that teleport inside the past with no goal check: Chauxnatte 80→81, Melina 87→88 (North Gustaberg `[S]`, Baudry), Yasmina 94→95 (`kStables`). A goal that was already past, or a search that ran with the fallback seconds at 0, could ride deeper in. Outposts already skipped a past landing. Zone lines, home points, guides, the warp spell, and rides already skipped a past landing unless the goal was past. Present zones have no zone line into `[S]`.

## Fix

`pastZone` is now `bots::pastZone` (`bot_route.h`, defined at `bot_route.cpp:77`) so the party gates and the shop can see it.

1. `partyWalkZone` (`bot_ai.cpp:1615`) is false for a past zone, same as Sky, Sea, and Dynamis. `partyRoutes` (`bot_ai.cpp:1622`) is false when either end fails that test, and otherwise requires `zoneReach` (zone lines only, 16 hops, cached). The same zone still counts. Every MOVE_PARTY pair gate uses `partyRoutes` and `travel()` when it is false. No `routeToZone`, so no 60 second retry:
   - `follow()` `bot_ai.cpp:1779`
   - real-player follow `bot_ai.cpp:13120` (also when MOVE_MISSIONS is on; the old code still planned a non-closed `follow` walk)
   - party meet `bot_ai.cpp:13263`
   - recruit `bot_ai.cpp:15050`
   - split-map follow `bot_ai.cpp:15150` (no walk; the existing away timer still leaves)
   - camp return `bot_ai.cpp:15320`, the remote handoff `bot_ai.cpp:15354`, and `walkRemote` `bot_ai.cpp:15306`
   - starter, when MOVE_PARTY is on (`bot_module.cpp:2044`): past, or `zoneReach` empty, uses the same `goes to` + `travel()` as the switch off, and clears `toStarter`
2. A member who is not the party leader, not on a mission, and not in a fight: if that `travel()` does not move them, `leaderUnreachable` (`bot_ai.cpp:1652`) uses the existing leave (`leaves the party: leader is on another map`, `leaveParty`, `endRoute`) after `kLeaderAway` (60 seconds). A one-tick bazaar or zone-pass deferral does not drop the party. If the planner already refused the pair for the hop cap, `holdLeader` (`bot_ai.cpp:1682`) stands for that window and then leaves, instead of searching again. The clock is `Bot::leaderReachAt` (`bots.h:2248`). The leader's own camp walk, a recruit yank, a party meet, and a starter trip do not leave. `dropPartyRoute` only ends a party walk, not a mission.
3. Free-time does not enter the past. Shop, weapon, armour, shelf, price, and sell picks skip a past counter (`pastShop`, `bot_shop.cpp:181`). `routeFree` (`bot_route.cpp:7097`) refuses a past destination and logs it, and if the bot is already standing in `[S]` with a present errand it `travel()`s out. `blocksPast` (`bot_route.cpp:392`) keeps a free-time label out of a past landing even when the goal is past: zone lines, home point, survival guide, warp spell, ship, exit, outpost, and the MV6 chocobo hop (`bot_route.cpp:5332`). A mission whose goal is in the past can still take those edges. Stay-in-zone chocobo rentals are unchanged.
4. `failRoute` (`bot_route.cpp:628`) logs `route failed (<label>): <reason>` from `walk.tripWhat` (or `walk` when the walk has no label). The dynamis-interior line and the starter in-zone `no path` line use the same shape.

## Log lines

- Party `[S]` and a pair with no zone line no longer log `route failed`. They `travel()`.
- Still a walk, and it still fails: `bots: <name> route failed (<label>): <reason>` (`pfollow`, `camp`, `recruit`, `party`, `starter`, `shop`, …).
- Cannot reach the leader: `bots: <name> leaves the party: leader is on another map`
- Free-time destination in the past: `bots: <name> route failed (shop): past zone` and the caller's `bots: <name> stops shopping: no path`
- Starter with no walk: `bots: <name> goes to <zone> to level (level N)`
- A guide hop into `[S]` for a shop should stop. A mission whose goal is in the past can still log `bots: <name> walks to a survival guide toward <zone>`

## Review fixes

- bot_ai.cpp walkToRealLeader leave: fixed. A bot never leaves a real player's party. The leave clock runs only for a pool party (bot leader, no real player), and this follow no longer starts it.
- bot_ai.cpp travel() refusals: fixed. travel() returns why it did not move. Event, zone-loop, swap, Harem, bazaar, zone-travel hold, zone pass, follow-only hold, and a mission trip are refusals. Only TravelResult::Failed counts, and only while following the party leader, so a named partner does not drop the party.
- bot_ai.cpp hop cap: fixed. The leave clock starts on the failure tick, and the member leaves when that hop-deny expiry passes (leaderHopUntil) instead of searching again.
- bot_ai.cpp closed walk: fixed. Any failed closed party walk toward the pool leader (boarding permit, stuck, no path, or anything else) counts toward the leave, so it cannot retry forever.
- bot_ai.cpp stale leave clock: fixed. leaderReachAt is cleared whenever the member is in the leader's zone, including the same-zone follow, a fight there, and a party change, so one later miss cannot leave immediately.
- bot_module.cpp starter instant trip: fixed. travel() runs first. The trip is cleared and "goes to ... to level" is logged only when the move starts. Any other result sets the same starter retry hold as a failed walk.
- bot_route.cpp chocobo past landing: fixed. blocksPast is checked on its own before the license note, so a stable skipped for the past does not set chocoboNoted.
- bot_ai.cpp party-join indentation: fixed. The notedParty check is back at the block's indent.
