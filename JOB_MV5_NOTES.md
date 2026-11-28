# Job MV5 notes

Stage 5 only. With `MOVE_FREE` on, a free-time errand walks zone lines instead of calling `travel()`. The switch defaults to false (`settings/bots.lua.example:267`, `bots.h:1256-1259`). `FRESH_START` forces it on, and it does not need `MISSIONS`. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

A switch that is off keeps today's `travel()`. A switch that is on never uses `travel()` as a quiet fallback. A search that does not get a plan slot this tick returns `Moving`. The errand waits. It does not teleport. The live cap is `MOVE_PLANS_PER_TICK` (default 8) and `MOVE_PLAN_MS` (default 2). Auction's 4 starts a minute can ask for more plans than that. The extras wait.

`balance` (`bot_module.cpp:3427`, source `balance`) and `placeAt` (`bot_world.cpp:739`, also `bot_module.cpp:3407`) are unchanged. The Dynamis interior is not a destination. `routeFree` fails that walk (`bots: <name> route failed: dynamis interior`). `approachDynamis` still aims at the entry zone. `travel()` into Dynamis is still refused.

## What changed

- `bots.h:1253-1267` reads `MOVE_FREE` and names the errand labels. A walk with one of those labels does not take the instant hop.
- `bot_route.h:34-38` `routeFree` is the free-time zone change. It does not call `travel()`.
- `bot_route.cpp:3302-3305` `skipsInstantHop`. `doFallback` and the rest-of-trip block (`bot_route.cpp:3319`, `:3358`, `:4530`) fail the walk instead of calling `travel()`. A paid warp is still offered when `MOVE_WARPS` is on. That warp is a menu or a cast, and it is logged.
- `bot_route.cpp` `routeFree`. A Dynamis interior returns `Failed` (`route failed: dynamis interior`). A priced bazaar returns `Holding` until the replay has cleared prices. A swap hold returns `Holding`. Otherwise it is `routeToZone`. `Arrived` and `Failed` call `endRoute`, so the fallback count does not carry into the next errand. `Failed` is `bots: <name> route failed: <reason>` (`bot_route.cpp` `failRoute`). `Moving` is a walk, a pause, or a plan that is waiting for a slot.

The walk line is the one stage 1 already writes: `bots: <name> walks to zone line <tag> toward <zone>` (`bot_route.cpp:4695`).

## Callers

Each one calls `routeFree` only when `MOVE_FREE` is on. The `travel()` on the other branch is the switch-off path.

| Caller | Walk | Switch off | Give-up |
|---|---|---|---|
| `seekPrey` resume | `bot_ai.cpp:3565` | `bot_ai.cpp:3596` | Drop the spot. Next look is `kPreyMove` (2 minutes). Log is `route failed` |
| `seekPrey` new camp | `bot_ai.cpp:3668` | `bot_ai.cpp:3688` | Same. The pick line is still `bots: <name> moves on to find prey (level N)` |
| `roamStarting` resume | `bot_ai.cpp:5531` | `bot_ai.cpp:5561` | Same clock, label `roam` |
| `roamStarting` new camp | `bot_ai.cpp:5632` | `bot_ai.cpp:5652` | Same |
| `goToSpot` | `bot_ai.cpp:5113` | `bot_ai.cpp:5125` | Returns false. The activity caller stops it: `zone unloaded`, `camp unloaded`, `no starting area`, `point unloaded`, or seeking clears the spot (`bot_ai.cpp:6414`, `:6594`, `:6623`, `:6716`, `:6845`, `:6897`). `bots: <name> stops <activity>: <reason>` (`bot_ai.cpp:3771`). Next pick is `kActivityGap` (3 minutes) |
| Fishing | `bot_trade.cpp:3009` | `bot_trade.cpp:3022` | `bots: <name> stops fishing: no path` (`bot_trade.cpp:2619`). Next fish is 10 minutes |
| Crafting | `bot_trade.cpp:3560` | `bot_trade.cpp:3573` | `bots: <name> stops crafting: no path` (`bot_trade.cpp:3190`). Next craft is 10 minutes |
| Shop | `bot_shop.cpp:2150` | `bot_shop.cpp:2161` | `bots: <name> stops shopping: no path` (`bot_shop.cpp:2153`). Next shop ask waits 3 minutes (`shopCrossAfter`) |
| Bazaar sit | `bot_shop.cpp:3293` | `bot_shop.cpp:3300` | `endSit` `"no path"`, then `bots: <name> stops bazaar: no path`. Next activity pick is 3 minutes. The sit clock is not paused on the road |
| Bazaar replay | `bot_ai.cpp:12580-12593` | `bot_ai.cpp:12584` | Prices are cleared first (`bots: <name> closes the bazaar: leaving`, `bot_shop.cpp:3621`). A free-time label then walks. A Dynamis interior, or any other label, still calls `travel()`. A failed walk is the errand's own give-up above |
| Auction | `bot_auction.cpp:1819` | `bot_auction.cpp:1833` | `bots: <name> skips the auction house: zone` (`bot_auction.cpp:712`). The activity stops and `ahRest` is the existing trip gap (default 30 minutes) |
| Dynamis entry | `bot_ai.cpp:7850` | `bot_ai.cpp:7865` | `route failed`, then the bot stands for 60 seconds before another plan. The interior is not the goal |

Same-zone yards are the existing `walkTo`. `routeToZone` stops at the zone line.

Engaged or healing does not replan. `seekPrey` and `roamStarting` return before `routeFree`, so the walk stays and the next calm tick resumes it. The other errands hit the pause already inside `routeToZone`.

## How to test one caller

`MOVE_FREE` on. `MOVE_MISSIONS` off, so a mission bot still teleports and this stage is the only walker. One bot. The pass is `walks to zone line`. A zone change with no walk line is the old `travel()`. `zone loop` during the walk is a failure.

- **Fish.** `ACTIVITIES` on. The bot is in the zone next to the water, with a rod and bait. `bots: <name> goes fishing at <zone>` (`bot_trade.cpp:2884`), then the walk line, then they cast. `balance` is a different bot: a player zone fills with `travel` / `placeAt`, and that log does not say `walks to zone line`.
- **Craft.** Same, with materials and a guild in another zone. `goes crafting`, then the walk line.
- **Shop.** A full bag and a vendor in another city. `goes shopping`, then the walk line. A bot with a priced bazaar logs `closes the bazaar: leaving` before the walk line.
- **Bazaar.** `BAZAAR` on, goods to list, the row in another zone. `takes up bazaar`, then the walk line. If the hop cap fails, they stay and the next pick is 3 minutes later.
- **Auction.** `AH_ENABLED` on, something to list, the city in another zone. `takes up auction`, then the walk line. Four starts in one minute do not teleport when the plan cap is full. They wait.
- **Hunt.** A bot under `SOLO_BELOW` in a starter zone whose camps are gone. `moves on to find prey`, then the walk line toward the other starter. `roamStarting` is the same walk inside a Solo activity, without the level gate.
- **Activity spot.** A Solo, Farm, Gather, or Seeking bot whose spot is another zone. The walk label is `solo`, `farm`, `gather`, or `seeking`.
- **Dynamis entry.** `DYNAMIS` on, a real ally inside, this bot outside the entry zone with an hourglass. The walk line names the entry zone. They do not appear inside Dynamis. The markings walk is unchanged once they are in the entry zone.
- **Key off.** `MOVE_FREE` false. The same errand calls `travel()` and there is no walk line and no `route failed`.

## Not confirmed

- This tree was not compiled, and the client was not launched.
- The hop estimate is still a straight line. A line the mesh cannot reach ends in `route failed` (or one paid warp when `MOVE_WARPS` is also on). It does not call `travel()`.
- With `MOVE_FALLBACK_SECONDS` at the default 60, a stuck free-time walk fails or takes that one warp. It does not get the line replan that `MOVE_FALLBACK_SECONDS` 0 uses. The instant hop is what this stage removes.
- A plan that is waiting for a slot was not timed against 580 bots. The walker already returns `Moving` without teleporting when the slot or the 2 ms wall is spent.

## Review fixes

- `bot_ai.cpp` seekPrey city strand: fixed. A `MOVE_FREE` walk already on the road (`preySpot` set and `routeGoal` is that zone) runs before the starting-area guard. `runSolo` does not aim `activitySpot` back at the first field while that walk is in progress.
- `bot_ai.cpp` `bot.home` before the walk: fixed. `seekPrey` and `roamStarting` set `bot.home` when the bot has arrived in the camp's zone. A failed walk sets `bot.home` to `PChar->loc.p`.
- `bot_route.cpp` free errands never call `endRoute`: fixed. `routeFree` calls `endRoute` on `Arrived` and `Failed`. `stopActivity`, `stopGather`, `stopFishing`, `stopCrafting`, `releaseShop`, and `endSit` call `endFreeRoute` for that errand's label, and a dropped prey or roam spot does too. Replacing a free walk with a different goal drops the fallback count. A mission or citizen walk is left in place.
- `bot_route.cpp` swap hold never set by a walk: fixed. A free-label zone line (`tryCross`) and a free-label warp (`runWarp`) call `noteMoveSwap` when the line or warp is taken.
- `bot_shop.cpp` `bazaarHeldSource` dangling pointer: fixed. `gLeaveWhy` stores a `std::string` copy, and `bazaarHeldSource` returns that copy. The replay no longer keeps a pointer into `gWalks`.
- `bot_shop.cpp` `shopCrossAfter` blocks in-zone sells and buys: fixed. With `MOVE_FREE` on, the three-minute wait applies only when the chosen vendor is in another zone. A field spot or starter trip still holds every sell, as before.
- `bot_route.cpp` Dynamis interior returns `Holding`: fixed. `routeFree` logs `bots: <name> route failed: dynamis interior` and returns `Failed`, so the caller's give-up runs.
- `bot_ai.cpp` bazaar replay closes with no walk: fixed. A free-time hold is dropped without clearing prices when that errand is no longer going (including a party that will cancel it). A clear still returns for the rest of the tick. The errand walks on the next tick.
