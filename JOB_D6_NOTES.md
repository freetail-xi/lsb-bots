# Job D6 notes

Dedupe inside `bot_ai.cpp` only. No behaviour change was intended: same decisions, same log text, same packets, same queries. Differences between copies are parameters or were left at the call site.

`git diff --stat` for `bot_ai.cpp`: 496 insertions, 622 deletions (126 lines removed net).

## Done

### A1 #1 seekPrey / roamStarting
One `preyWalk`. `seekPrey` still applies the SOLO_BELOW and starting-area gate, then calls it.

Parameters:
- route label `"prey"` or `"roam"` (swap, `routeFree`, `travel`)
- `logMove`: only `seekPrey` logs `moves on to find prey`
- `crowdAlways`: `seekPrey` spreads whenever CROWD is on and does not fall through to `findCamps`. `roamStarting` spreads only in a starting area under SOLO_BELOW, then falls through when that picks nothing

Left as they were:
- `walkTo` is still `"prey"` for both. `roamStarting` already walked under `"prey"` while its routes said `"roam"`. That looks like a slip. Not changed.
- `seekPrey` still reads `PChar->PAI` with no null check. `roamStarting` still checks `PAI != nullptr` first.

### A2 #1 think() invite accept vs pilotInviteBlock + takeInvite
The shared tail is `inviteCloseTrips`, `inviteStopWork`, and `inviteWeapon`.

Parameters:
- `logPerson`: think() still logs `ends fishing with` / `closes bazaar with` and counts the interaction. `takeInvite` does not.
- `logWait`: think() still logs `waiting on a weapon`. `takeInvite` does not.

Left in the callers, because folding them would change behaviour:
- Gate order. think() declines an errand before it looks at zoning. `pilotInviteBlock` reports zoning first, and the pilot does not call `declineInvite` for that reason. Zoning in think() still skips the accept and does not decline.
- Alliance decline text. think() still logs `declines X's alliance` or `declines an alliance invite`. The pilot still gets the reason `alliance rules`.
- Zone-loop and stale party-row declines still run in think() after the trip stops. `pilotInviteBlock` still refuses those before `takeInvite`.
- A cast and a weapon wait do not return from `think()`. `takeInvite` still returns false for those, which is what keeps the pilot claim.
- The crafting line `ends crafting with` stays in think(). It runs while the cast is still going, before the accept body.

### A2 #2 stop every trip
`stopTrips` with a `TripStops` flag set.

- `considerHelp`: shop, auction, activity. `auctionAlways` so `stopAuctionTrip` still runs with no auction trip (that call closes an open delivery box).
- `pauseForHunt`: shop, auction only when `bot.auction` is set, activity, and the order clear.
- `pilotRelease`: activity, and gather only when the character is still there. Shop and auction stay off. The head-out clear stays after the helper.
- `abandonStuck`: fishing only in phase 0, then crafting and gather. Shop is still `releaseShop`, not `stopShopTrip`. The activity stop stays in the later else-if with the bazaar release.

The died block in `think()` was not folded in. It stops gather before fishing and crafting, and `stopGather` can itself stop the activity. The audit's unreachable copy in `think()` is not in this tree.

### A2 #5 travel()
- `travelRefusal` is the `refuseEvent` and Harem gate. `travelRefused` is `has_value()` on that, so a null character is still a refusal (`Failed`). `travel()` returns `RefusedEvent` or `RefusedHarem` from the same helper.
- `zoneMoveHold` is the 30-minute drop and the follow-only hold. `travel()` still returns `RefusedZoneTravel` or `RefusedFollow`. `walkZoneHeld` still returns true for either, then `zoneLoopBlocked`.
- The swap / loop / `noteMoveSwap` block is one copy. On a remote handoff, `zonePassHolds` is still tested first and returns `RefusedPass` before the swap or the loop counter run.

### A2 #6 party level span
`partySpan` is the centre from `recruitFor` and the live lo/hi. Both copies in `think()` call it. The `bot_module.cpp` copy was not touched. The pilot's span in `bot_pilot.cpp` is a different loop (null members, no recruit centre, lo starts at 1) and was left.

### A2 #7 passHelpLoot / passDrop
`recordPass` sends the absence packet, marks the slot, and logs `passes X for Y` through `dropName`. The name is a parameter: the pool player for `passDrop`, the help caller for `passHelpLoot`.

Left: a refused pass returns false from `passDrop` and still ends `passHelpLoot` with true. `passHelpLoot` does not require `poolPlayer`.

### A2 #14 partyCampZone
`partyCampMatches` uses `partyCampZone`, and still rejects zone 0 on its own (`partyCampZone(0)` would not). `partyAtOwnCamp` uses `partyCampZone` and still requires a non-zero id and `!partyQuietZone`. Cities stay quiet through `partyQuietZone`, which `partyCampZone` itself allows. Starter fields were already quiet through `partyQuietZone` (`inStartingArea`), so they were already false here.

### A2 #15 tripOwnsBot
The 11-term shop/fish/craft/auction/bazaar/farm expression. `retargetPartyMeet` still also bails on mission, hourglass, and bag. `onPartyMeet` still handles those three on their own, after the trip check.

### A2 #16 and #17 walkTowardReal
`stepToSpot` is the `followerKeepsPath` / `moveToward` / `noteFollowerPath` block. `fallbackWait` is the `MOVE_FALLBACK_SECONDS` or 60 read, still evaluated at each of the three sites. After `if (held) return;`, the `!held` tests were always true and are gone. The branch is the same.

### A2 #18 onPartyMeet give-up
`holdMeet` sets fails to 0, stores the until, and clears the meet. `parkMeet` uses `tick + moveHopMinutes()`. The hop-cap until from `routeHopUntil` still uses that until, not the minute clock. The mission-walk site still travels after `holdMeet`. The party-walk site still returns.

### A2 #20 joined a party
`noteJoined` formats `joined a party with {} ({}, {})`. The cross-map follow still greets. think() still sets `oweGreet`.

### A1 #7 dynamisBit
`dynamisBit` is `dynaByInside(zone)->bit`, or 0. Same zones, same bits 0 to 9.

### A1 #8 huntTarget / canHunt
`huntFieldReady` is the outdoors-or-dungeon, HPP, and MPP test. `canHunt` still returns false when `loc.zone` is null. `huntTarget` still does not, and still calls the field test directly.

### A1 #16 event counters
`clearEventCounts` zeros the ten counters. Both sites in `eventCensus` call it. The counters stay individual ints so the increment sites are unchanged.

### A1 #4 and A2 #3 real-player scans
Already shared in this tree: `realInParty` (any real PC) and `namedRealMember` (skips an empty name). `realNear` and `partyHoldsPlayer` and `pilotMoveBlock` use `realInParty`. `partyHasRealPlayer` and `realMemberName` use `namedRealMember`, so the hot path does not build a string. The empty-name difference is the one that was left.

## Skipped

Stopped once the remaining duplicates were small, cross-file, or not behaviour-preserving as a straight merge.

- A1 #2 `craftRows`, A1 #3 `healWake`, A1 #23 settings memo, A1 #24 zone mob lists, A1 #25 `partyFighting`, A1 #26 `pickHelm`, A1 #28 remote-leader cache, A1 #29 unbounded maps, A1 #30 crowd holds, A2 #4 `groupedWith`, A2 #12 `holdDoor`, A2 #13 `partySeekerZone`, A2 #25 `recruitFor`, A2 #26 raw `settings::get`. These are "better", not duplicate copies. Several would change query count or per-tick work. Left.
- A1 #5, #6, #20, #21, #22, #31, #32 and A2 #9, #10, #27, #28, #29, #30. Unused, unreachable, or stale comments. Not duplicate code.
- A1 #9 city-zone mask and A1 #13 FNV-1a. The other copies are outside `bot_ai.cpp`. A hash change would reshuffle per-bot choices. Not touched.
- A1 #10 `blueNameListed`, A1 #11 helm loops, A1 #12 `zoneRank`, A1 #14 rest blocks, A1 #15 path clears, A1 #18 blue guards, A1 #19 `campMob` / `skipMob`. Real duplicates, smaller than the ones above, and #19 disagrees on `IsEngaged` versus `animation == Attack`. Left.
- A1 #17 `ActivityWeights{}` is one line. Left.
- A2 #8 item labels. `passHelpLoot` now uses `dropName`. `wantLabel` and the copies in other files were left. Those files are outside this job.
- A2 #11 `noteNoSource` slots, A2 #21 `scrollThreatened`, A2 #22 `missionFarmSpot`. The first is a log-count cap the day map does not have. The other two differ (claim test, dead spawns). Left.
- A2 #23 one-line wrappers. Moving the targets out of the anonymous namespace into `bots.h` is a linkage change for a one-line saving. Left.
- A2 #24 `notePlayerFollow` / `stopHelp`. `stopHelp` also clears focus and the loot window. Not a drop-in. Left.
- A2 B1 `orders[]` past-the-end on a Charm order, and A1 B1 / B2. Bugs, not duplicates. Left as they are.

`groupedWith`'s tail still returns true after the party and alliance compares (A2 #4). That looks like a dead check. Not changed.

## Self-review

Two passes on the diff, then Bugbot and bot-reviewer.

- Bugbot reported one medium finding: `partyAtOwnCamp` calling `partyCampZone` would newly reject starter fields. That is not the case. The old return already required `!partyQuietZone`, and `partyQuietZone` is true for `inStartingArea`. Starter fields were already false. The validator dropped the finding. No code change.
- bot-reviewer: no issues.
- Own pass: prey labels, crowd fall-through, the PAI check, invite returns, auction-always versus guarded auction, `zonePassHolds` before the swap, and the refused-pass return from `passHelpLoot` all still match the old copies. The died-block stop order was the one sequence I did not merge, on purpose.

Build: `BUILD OK (lsb-bots-job-d6): 33 bot objects compiled` in `/home/cocien/src/server-grokbuild`. The log has no `error:` lines.
