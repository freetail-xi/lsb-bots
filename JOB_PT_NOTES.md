# JOB_PT notes

Walking for LandSandBoat bots. The server tree at `C:\Users\ryneb\src\freetail-server` was read only and was not changed. Nothing here compiles in this environment; every new call was checked against the server headers (includes, const, types).

`bots.PATH_GUARD` defaults to false through `settingOr`. While it is off, `walkTo` is `moveToward`, speed stays the 2x player scale, `settle` uses `groundBelow`, bazaar spots use the checks they already had, and the new logs do not print.

## Audit: every destination

`travel` (`bot_ai.cpp:4337`) is an instant zone change, not a walk. It already refuses `x == 0 && z == 0` (`ShowWarningFmt`, "not sent to zone … at the origin"). It lands on the caller's point: that point can sit in a wall, on another floor, or past a zone line. There is no path to fail. Callers:

| Caller | File:line | Where the point comes from | If it cannot be used |
| --- | --- | --- | --- |
| Follow a leader in another zone | `bot_ai.cpp:444` | Leader's live `loc.p` | Origin refused. Leader inside a wall or a mog house is not a walk. |
| Prey, other zone | `bot_ai.cpp:1806`, `1859`, `3315`, `3362` | Mob `loc.p` or a camp from `spotNear` | Origin refused. `spotNear` (`bot_world.cpp:239`) returns `around` when `findRandomPosition` fails, and a mob with no spawn is `(0,0,0)`. |
| `goToSpot` | `bot_ai.cpp:3112` | `Place` for the current activity | Zone not loaded: returns false, and the caller ends the activity ("zone unloaded"). |
| Head-out / return camp | `bot_ai.cpp:5240`, `5250` | Stored camp | 10 minute cap (`kReturnCap`). The walk after the zone change is separate. |
| Recruit into a zone | `bot_ai.cpp:5160` | Recruit spot | Same origin guard. |
| Fishing | `bot_trade.cpp:1426` | Water edge, or a camp for a whole-zone row (`pickWater`, `bot_trade.cpp:651`; whole-zone uses `campIn`, not `(0,0,0)`, `bot_trade.cpp:670`) | No water: the trip never starts. Shore can be off the mesh or across a zone line. |
| Craft, other zone | `bot_trade.cpp:1793` | Guild anchor, or the ring spot once placed | No guild zone: the trip does not start. |
| Shop | `bot_shop.cpp:849` | Vendor row `x,y,z` | Unset vendor can still be `(0,y,0)`. 20 minute cap. |
| Bazaar | `bot_shop.cpp:1917` | A row point in Port, Upper, or Lower Jeuno | "no spot" if none pass the keep-outs. |
| Auction | `bot_auction.cpp:1395` | Hardcoded counter, or the live "Auction Counter" NPC | Activity clock. |
| Level place / balance | `bot_module.cpp:894`, `1872` | Camp or level place | Origin refused. |
| Bazaar hold resume | `bot_ai.cpp:4673` | The place stored while prices were cleared | Origin refused. |

`walkTo` (`bot_ai.cpp:4317`) is the on-foot errand. It calls `moveToward` (`bot_ai.cpp:390`). `moveToward` reuses the path already on the bot and only rebuilds when the goal moves. If the pathfinder returns nothing, `stepSafely` slides along the navmesh, warps to the closest mesh point, or walks a straight line when the zone has no mesh. Before this job that was the whole failure policy, except the citizen's own timer below. With `PATH_GUARD` on, `guardWalk` (`bot_move.cpp:426`) runs first and may refuse the point.

| Walk | File:line | Point | Failure before PATH_GUARD |
| --- | --- | --- | --- |
| Prey | `bot_ai.cpp:1812`, `1866`, `3321`, `3368` | Mob or camp | Stands on a failed path until the prey timer. In-zone `(0,0,0)` was not refused. |
| `goToSpot` | `bot_ai.cpp:3117` | Activity `Place` | Same. Label is the activity name (`solo`, `farm`, `fish`, …). |
| Solo stand | `bot_ai.cpp:3487` | `spotNear` around the cluster | `spotNear` can return the center, inside a wall. |
| Farm spot | `bot_ai.cpp:3611` | Activity spot | Same. |
| Gather | `bot_ai.cpp:2237`, `3671` | HELM NPC `loc.p` | Point models sit off the mesh. Arrival is 4 yalms (the trade is accepted to 6). A hidden point ends the trip. Cap is the gather trip. |
| Head-out camp | `bot_ai.cpp:5265` | `returnCamp` | Arrival 30 yalms. 10 minute cap, then idle. |
| Recruit camp | `bot_ai.cpp:5485` | Gathering spot | Arrival 4. Then `moveToSpot` of `spotNear` around camp. |
| Fishing | `bot_trade.cpp:1435` | The stand from `pickWater` | Trip runs to 15 minutes, then "15 minutes". |
| Guild | `bot_trade.cpp:1808` | `spotNear` 1.5–3.5 around the guild anchor (`kGuilds`, `bot_trade.cpp:116`) | Two crafters can stack. Fallback to the anchor can be inside the counter. 15 minute cap. |
| Shop | `bot_shop.cpp:870` | Live NPC, else the vendor row | Counter NPCs are inside the stall. Talk range 6, arrival 5.5. "too long" at 20 minutes. |
| Bazaar | `bot_shop.cpp:1927` | Row point | On arrival, rechecked against zone lines (12), NPCs (8), and other sellers (2.5). Next index, then "no spot". |
| Auction | `bot_auction.cpp:1411` | Counter coord or the NPC named "Auction Counter" | Arrival 3. Activity clock. |
| Citizen | `bot_citizen.cpp:566` | Random visible NPC (`pickStop`, `bot_citizen.cpp:225`) or `bot.home` (login position) | Own give-up: 2 minutes, or 10 seconds with under 0.4 yalms gained and no path (`bot_citizen.cpp:575`). Skips names containing Door, Gate, Moogle. Can target another floor. Does not use `travel`; outside the city they stand. |
| Pull a mob | `bot_pull.cpp:1667` | Mob `loc.p` | Pull deadline gives up. The mob moves. |
| Pull back to camp | `bot_pull.cpp:1731` | Camp | Same deadline. |
| Song | `bot_combat.cpp:1113` | A party member or a spot beside them | Own song-walk timeout. The target moves. |

These move, but they are not `walkTo`. `PATH_GUARD` does not apply stuck detection or the ring to them. City walk-speed and the floor snap still apply, because those sit on the path owner and on `settle`.

| Move | File:line | Point | Failure |
| --- | --- | --- | --- |
| Follow | `bot_ai.cpp:435` | Leader. `WarpTo` past 50 yalms (`kRegroupDistance`), then a mesh snap if more than 1 yalm off. Otherwise `moveToward` to 3 yalms. | Leader in a wall: the mesh snap after the warp. Not an activity. |
| Battlefield door | `bot_ai.cpp:563` | Entrance NPC, within 3 | Gives up after 3 tries (`kEntryTries`). Does not open city doors. |
| Wander | `bot_ai.cpp:639` | `PathAround` a random NPC at 2.5 in a city, or `RoamAround` outdoors | No path: stands until the next wander. Skips the same door and moogle names. |
| Fight / keep range | `bot_ai.cpp:729`, `768` | `combatSpot` (`bot_move.cpp:664`), an arc behind the mob via `nearPosition` | The angle can be inside a wall. `pathNear` snaps to the mesh. The target moves. |
| Camp spread | `bot_ai.cpp:5391`, `5499`, `5512` | `spotNear` 1.5 to the camp spread | Fallback is the camp center. |
| Step off someone | `bot_ai.cpp:5380` | A short `moveToward` | Not a destination. |
| Raise | `bot_ai.cpp:5526` | Dead player, within raise range | No give-up of its own. |
| Login place | `bot_world.cpp:321` `placeAt`; `bot_module.cpp:1074`, `1099`, `1852` | DB position, camp, or `spotNear` | Not a walk. A bad pool or camp row can be `(0,0,0)` or a wall. `settle` runs after they move. |

No current walk targets a moogle. Job change does not walk. Citizens and wander skip that name. The ring still applies if some later destination is within 1.25 yalms of a Moogle NPC.

### Points that go bad

- **Origin.** `travel` refuses `x == 0 && z == 0`, which covers `(0,0,0)` and `(0,y,0)`. `walkTo` did not, until `PATH_GUARD`. Whole-zone fishing uses a camp. Guild and vendor tables are nonzero. A mob spawn that was never set is still `(0,0,0)` for an in-zone walk.
- **Inside a wall.** Angle spots (`combatSpot`, `spotNear`'s fallback to `around`), NPC counters, HELM points, and bazaar rows. Bazaar rows were not checked against the navmesh.
- **Another floor.** Guilds: Reinberta in Bastok Markets at y `-6.814`, Peshi Yohnts in Windurst Woods at y `-5.249`, Cheupirudaux in Northern San d'Oria at y `11.999`. Jeuno zones are separate, but Port (y about 8) and Upper (y about -3) are stacked decks. `groundBelow` (`bot_move.cpp:124`) casts from `y - 1.5` toward `y + 6` and takes the first hit downward. XiMesh treats larger Y as down ("Y is negative-up"). On a stacked city that ray can lock onto the lower floor when the path's y is already a little below the upper deck. `findClosestValidPoint` searches 60 yalms of height, so a mesh snap can change floors too.
- **Zone line.** Only bazaar spots keep 12 yalms off a hardcoded list (`kPortLines`, `kUpperLines`, `kLowerLines`). `CZone::m_zoneLineList` is private (`zone.h:330`); only `GetZoneLine(id)` is public, so a walk cannot scan every line. A path can still cross a line and zone. The Upper Jeuno row was already moved off the Lower Jeuno line near `(4.76, -1.80, -54.88)`.

## What PATH_GUARD changes

Read with `settingOr<bool>("bots.PATH_GUARD", false)` in `pathGuard` (`bot_move.cpp:331`). Declared at `bots.h:738`.

### Stuck (`bot_move.cpp:426`, `bot_ai.cpp:4461`)

Only `walkTo`. Follow, combat, wander, and camp `moveToSpot` are unchanged.

Progress is the drop in 3D distance to the fitted goal. Under 2 yalms in 15 seconds clears the path once (`repaths`) and starts a second window. The pathfinder builds one new path on the next `moveToward`. A second window logs exactly

`bots: <name> stuck going to <what> in <zone> at x,y,z`

(one decimal), counts `gave up`, and returns no goal, so `moveToward` is not called. Gaining 2 yalms clears the strike. A mob or a leader who shifts by 2 yalms or less is the same walk; the window is not reset by that. A shift over 8 yalms counts as a new walk. Two seconds without a `walkTo` (a talk, a cast, a step aside) pauses the window and does not clear a strike.

`abandonStuck` runs in `think` at `bot_ai.cpp:5060`, before the endgame and citizen work, and consumes the give-up once.

- Farm sit (`egSit`, activity still `None`): sets `activityUntil` to now. `onBazaarSit` (`bot_shop.cpp:1907`) then ends it as "too long" on this same tick, and the sell is marked finished. The spot stays blocked so a restart does not walk into it again.
- Not an errand (head-out, pull, camp, song): the block stays. `walkTo` does nothing while the requested point is within 2 yalms flat and 3 yalms of height of the blocked point. The pull deadline and the 10 minute head-out cap finish it. One log.
- An errand (citizen, shop, fish, craft, gather, bazaar, auction, prey, or any activity): clears the block, clears the path, and drops the trip. Citizen calls `citizenSkip` (`bot_citizen.cpp:336`). Fish, craft, and gather call their stop helpers, which also print their usual one-line stop (`stops fishing: stuck`, and the same for craft and gather). Shop is cleared with `shopSellAfter` three minutes out and no second line. Prey waits two minutes. `stopActivity(..., "stuck")` runs when an activity is set; a bazaar left with no activity is released. `nextActivity` is at least three minutes out (`kActivityGap`), which is the return to the activity picker.

### Bad points (`guardWalk`, same function)

The navmesh and NPC scan run only when the requested point moves, not every tick. The fitted goal is reused.

- `x == 0 && z == 0`: log `bots: <name> drops the origin going to <what> in <zone> at x,y,z`, count `gave up`, and take the same give-up path. Never walked.
- A Normal NPC within 1.25 yalms flat and 3 yalms of height is the thing being walked to. The goal becomes a ring slot (`ringAround`, `bot_move.cpp:336`).
- Otherwise the point must be `validPosition`, or `findClosestValidPoint` within 5 yalms and within 4 yalms of height. A real move of more than 0.05 yalms counts as `snapped`. Anything else logs `bots: <name> drops a point off the mesh going to <what> in <zone> at x,y,z` and gives up.
- `NullNavMesh::validPosition` returns true, and a zone with no mesh is a `NullNavMesh`, not a null pointer. Those zones are not dropped.

### Crowding

Ring: 8 angles, radius `1.5 + (slot % 3) * 0.5` so 1.5, 2.0, or 2.5 yalms. That is inside the 3 yalm auction and citizen arrivals, and inside the 5.5 yalm shop arrival. The caller's arrival test is still against the NPC, not the ring. Preferred slot is `charId % 8`. A slot is skipped when the mesh point is more than 5 yalms away or more than 4 yalms of height off the NPC, or when someone is already there (1.3 yalms, or 1.0 if they are a real player). Only people within 4.5 yalms of the NPC count. If every slot fails, the NPC point itself is used, then the snap-or-drop above. A snap is counted only for the slot that is returned.

Craft stands (`bot_trade.cpp:1740` and `1800`) replace `spotNear` with `ringAround` the guild anchor only while the flag is on. Shop, auction, citizen, and gather destinations are the NPC, so `walkTo` rings them. Bazaar rows stay more than 8 yalms from NPCs, so they are not re-ringed. Fishing and prey usually are not within 1.25 of an NPC.

Bazaar (`spotOk`, `bot_shop.cpp:1446`): the existing rejects stay. 12 yalms from the hardcoded lines, 8 from any NPC, 2.5 between sellers. That already meets "2 yalms apart", "3 yalms from a zone line", and "not on an NPC". While the flag is on, a spot is also rejected when a Normal NPC within 3 yalms flat says door or gate, or is facing the spot (`facing` cone 64, about 90 degrees on the 0–255 rotation byte). With the 8 yalm NPC sphere still in place that extra test does not fire. It is there so a later loosening of the 8 yalm sphere still keeps doorways and the front of an NPC clear. Zone lines cannot be enumerated, so the 3 yalm line rule is the existing 12 yalm list.

### Courtesy

Speed (`BotPathOwner`, `bot_move.cpp:50`): in a city, within 5 yalms of a real player (not a pool character, not in a mog house), `baseSpeed` is unscaled and `updateSpeed(false)` reports walk speed. Otherwise the old 2x scale. `PATHFLAG_RUN` does not make a player run; `CBattleEntity::UpdateSpeed` applies the run multiplier to mobs only. The scan is cached for 500 ms. It is the one PATH_GUARD effect on follow and combat, and only in a city, and only while the flag is on.

Step aside (`asideStep`, `bot_move.cpp:568`), called from `think` at `bot_ai.cpp:5448` when the flag is on, there is no target, and the bot is not engaged. Combat and pulls return earlier, so they do not step aside. The nearest real player within 2 yalms flat, facing the bot (cone 64), and still within 0.4 yalms for 3 seconds. `sidestepPosition` at +2 then -2 yalms, y kept from the bot, snapped to the mesh, not within 1 yalm of that player and not on another person. `moveToward` that point for up to 3 seconds, then an 8 second cooldown. Those 3 seconds skip the citizen, the follow, and the errand. The stuck window pauses across them.

A bot never stops on a real player: a ring slot within 1 yalm of one is skipped, and so is a step-aside point.

### Height (`groundNearest`, `bot_move.cpp:154`)

`settle` (`bot_move.cpp:326`) uses this only while the flag is on. It queries XiMesh at `y - 8`, `y - 4`, `y`, and `y + 2`, and keeps the floor closest to the path's own y when the gap is under 6. A farther floor is ignored and the path y is kept, so `groundBelow` cannot drop the bot onto the deck underneath. A null mesh or an empty query leaves y alone. `NullXiMesh::query` returns empty, and every zone has a mesh object.

### Logs and tick cost

One line when a walk is given up or a point is dropped. No line on the repath. Census from `notePathCensus` (`bot_move.cpp:400`), called at `bot_ai.cpp:4653` after the pathfinder is restored. While the flag is off it returns immediately. The first call while on only arms a 10 minute timer. Then, and every 10 minutes:

`bots: path: walks N, repaths N, gave up N, snapped N`

`walks` increments when a new destination is accepted (including one that is then dropped). Counters reset after the line. The map of walks is not pruned; it is one row per character id.

No full path is built per bot per tick. The bot's existing path is reused. A repath is one `Clear`, then the next `moveToward` builds one path. The NPC and navmesh work in `guardWalk` runs when the destination changes.

Labels passed to `walkTo` (default "a spot"): `prey`, the activity name from `goToSpot`, `a gather point`, `solo`, `farm`, `camp` (head-out and the recruit spot), `fishing`, `a guild`, the shop NPC name or `a shop`, `a bazaar`, `a monster`, `camp` (pull), the citizen stop's name, `a song`, `the auction house`. The name is `PChar->getName()`. The zone is `prettyName` of `CZone::getName()`.

## Settings

`settings/bots.lua.example:110`:

```lua
PATH_GUARD           = false, -- Stuck walks, off-mesh points, crowding, city courtesy, and multi-floor height
```

`settings/bots.lua` was not edited. A missing key reads as false via `settingOr`, because `settings::get` returns 0 for a missing key.

## Assumptions

- FFXI Y matches `groundBelow` and XiMesh: larger Y is down. Detour flips Y internally; the points we compare are already converted back.
- A zone with no navmesh reports every point valid. Off-mesh drops apply only where a real mesh says the point is invalid.
- A mesh snap more than 4 yalms of height from the destination is a different floor and is dropped, because `findClosestValidPoint` searches 60 yalms of Y.
- Stuck detection is only on `walkTo`. Party walks that use it log once and wait out the timer they already had.
- The give-up line is the stuck or drop line. Fish, craft, gather, and an activity also print the stop line their helpers already print when a trip ends. Shop does not add a second line.
- Ring radii stop at 2.5 so an arrival of 3 still counts as arrived at the NPC.
- City courtesy is unscaled walk speed, not `PATHFLAG_RUN`.
- Bazaar "3 yalms from a line, 2 yalms apart, not in front of an NPC" is already met by the 12 / 2.5 / 8 checks. The door and facing test is the explicit form, and it is idle while those checks stay.
- Zone lines cannot be listed. A walk can still cross one.
- A farm sit that gives up ends on this tick through the existing "too long" path and is marked finished. It does not start another sit at the same point.
- The citizen's own 10 second / 2 minute give-up still runs. `PATH_GUARD` is a second one, at 30 seconds of no progress, and it uses the same "pick another stop" wait.
- `gWalks` is not pruned.

## Seen, not built

Left for a later job. Nothing in this module boards or clicks these.

- City and dungeon doors that need a click. Navmesh door polys may be crossed or may stop a path. `followIn` only clicks a battlefield entrance. Citizens and wander skip Door and Gate by name. The bazaar check refuses a spot whose NPC name says door or gate. Nothing opens the door.
- Elevators and airships (Port Jeuno, Bastok Mines, Kazham, and the rest). Not boarded.
- Ferries and boats (Selbina–Mhaura and the others). Not ridden.
- The lifts in Port Jeuno between the terrace and the docks. Not used.
- Walking a chain of zone lines. `travel` is a zone jump. The zone-line list is private, so a walk cannot plan through it.
- Homepoint, Survival Guide, and waypoint teleports. Not used as walks.
- A moogle for a job change. No walk targets one today.

## Test plan for M1RV

`PATH_GUARD` stays false in `settings/bots.lua` unless the test turns it on. This tree does not write that file.

1. Flag off. Bots take the same paths as before this change. No `bots: path:` line, no `stuck going to`, no `drops the origin`, no `drops a point off the mesh`. A bot in a city still runs at the 2x scale past a real player. `settle` still uses the downward ray.
2. Flag on, two bots sent to one shop, one guild, and the auction counter. They stand on different angles, 1.5 to 2.5 yalms out, and neither stands on a real player who is already in a slot. Each still counts as arrived (shop 5.5, auction 3, citizen 3, guild 4).
3. A destination off the mesh snaps to a point within 5 yalms on the same floor, or prints one `drops a point off the mesh` line and the trip ends. An in-zone walk to `(0,0,0)` prints one `drops the origin` line and is not walked. `travel` to the origin still prints the old warning and does not zone.
4. A bot boxed in for 15 seconds repaths once (no log). The next 15 seconds with under 2 yalms of progress prints one `bots: <name> stuck going to <what> in <zone> at x,y,z` and the bot goes back to picking an activity after about 3 minutes. Fish, craft, and gather also print their usual stop line once. A shop does not print a second line.
5. About 10 minutes after the flag is turned on, one `bots: path: walks N, repaths N, gave up N, snapped N`. Nothing before that. Counts match the walks, the single repaths, the give-ups, and the snaps from the steps above.
6. In a city, a bot within 5 yalms of a real player uses walk speed. Farther out, it uses the 2x run scale again. Outside a city the scale does not change.
7. A real player standing still, facing the bot, within 2 yalms, for 3 seconds: the bot steps about 2 yalms to the side, then continues. It does not step while fighting or pulling. It does not step onto that player.
8. Bastok Markets (Reinberta, y `-6.814`) and the Jeuno decks (Upper bazaar near y `-3`, Port near y `8`): a bot pathing on the upper deck is not dropped through the floor. A destination whose only mesh point is more than 4 yalms of height away is dropped, not snapped onto the other floor.
9. Bazaar spots stay at least 2.5 yalms apart, at least 12 yalms from the listed zone lines, and at least 8 yalms from NPCs. None sit in a doorway or in front of an NPC.
10. A party pull or a head-out that gets stuck prints the line once and then waits out the pull deadline or the 10 minute cap. It does not disband and it does not log again while the point stays put.
11. A farm party's Jeuno sit that gets stuck ends that sit (the existing "too long" close) and does not immediately sit the same spot again.
