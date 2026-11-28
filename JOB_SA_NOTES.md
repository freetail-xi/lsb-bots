# JOB_SA notes

Scaling stage (a): A1 and A2 from `SCALE_DESIGN.md` sections 1–2 and 6(a), plus the soak `pos_y` write. `settings/bots.lua` was not touched. `TICK_PROFILE = false` is in `settings/bots.lua.example` line 32. Nothing was committed. The game was not launched. The server tree was not edited.

Build fixes: `timedQuery` is gone. It forwarded the query, and `db::preparedStmt` only accepts that text as a literal at the call. Each call is `db::preparedStmt` again, with a `bots::BotDbTimer` (`bots.h` lines 229–234) in that scope. A call that is a whole statement has the timer in a block around it. A call inside a larger expression has those same two lines in a small lambda, so the timer ends when the query returns. The flush and `SaveCharPosition` spans are unchanged. Nothing was committed. The game was not launched.

## A1. What is timed, and how

`TICK_PROFILE` defaults to false (`bots.h` lines 64–66, read once a tick at `bot_module.cpp` line 740). While it is off, a span is one bool check and does not read the clock. While it is on, the clock is `std::chrono::steady_clock`, not `timer::now()`, so the off path never takes a time sample (`bots.h` lines 158–225).

A span of a part that is already open does not add again. A mob walk that itself walks the zone is counted once, in the outer span (`bots.h` lines 176–225).

Once a minute the existing `bots: tick` line grows a `profile` tail when the switch is on (`bot_module.cpp` lines 760–764). When it is off, the line is the old one and the counters are still cleared (lines 766–772). The snapshot is taken before `tickCount_` is zeroed. Each number is milliseconds of that section per module tick: the minute's total, divided by the tick count.

| Section | What it covers |
| --- | --- |
| idle | A `think` that stood idle, from the start of that `think` to the stand (`bot_ai.cpp` lines 7665 and 8654–8678), minus time already inside another section. A bot who keeps going adds nothing |
| mob | Every `ForEachMob`, through `profiledMobs` (`bots.h` lines 236–247). The call sites are the old walks |
| path | `PathTo` and `PathAround` (`bot_ai.cpp` lines 624–627), `RoamAround` (line 1115), the town stroll `PathAround` (line 1165), and `FollowPath` (`followStep`, lines 607–617) |
| route | `resume` after a plan slot is taken (`bot_route.cpp` line 623). The 8-plans / 2 ms budget is unchanged |
| settle | The whole of `settle` (`bot_move.cpp` line 324) |
| party | `follow` (`bot_ai.cpp` line 886). Party members and an alliance following its main leader both come through there |
| db | Every bot `db::preparedStmt`, timed by a `bots::BotDbTimer` in that scope (`bots.h` lines 229–234). The query text is a literal at the call. Also the wall time of `persist::flush` and `SaveCharPosition` on logout (`bot_module.cpp` lines 2960–2963) and of `SaveCharPosition` on a handoff (line 2589) |

`follow` calls `moveToward`, and that path time is inside the party span and also in `path`. Idle does not include that stretch: a non-idle span marks its wall time once, including a path span nested in party (`bots.h` lines 191–231), and the idle add subtracts it. The other sections still overlap with each other, so they will not add up to the average.

The profile's own cost, with the switch on, is one clock read per span, and one more at each end of an outermost non-idle span so idle can subtract that stretch. A few spans per bot, a few hundred bots, is a few thousand reads. A `steady_clock` read is tens of nanoseconds, so the added time is about 0.1 ms, under 1% of a ~65 ms tick. With the switch off there is no clock read.

### Zone server time

Not logged. `CZone::createZoneTimers` schedules `ZoneServer` as its own job on the main thread every 400 ms (`server-grokbuild/src/map/zone.cpp` lines 1125–1130, `map_constants.h` lines 47–50). That job is not inside the bot module timer. The scheduler token has no last-duration field (`scheduler.h`). Reading it would mean editing `server-grokbuild`. The gap between bot ticks includes the 400 ms wait, so it is not a zone measurement either. The line does not invent a zone number.

`SaveCharExp` on a ding, `SaveCharJob`, `SaveSpell`, and `SaveCharEquip` are server functions the bot calls. They are not in the db number. Batching `SaveCharExp` is the later database row in section 2 and was not changed.

## A2. Idle return

`combatTarget` walks every mob in the zone (`bot_ai.cpp` line 670, called at line 8694). A solo who is idle and not under attack returns before that walk (`bot_ai.cpp` lines 8687–8691).

`underAttack` (`bot_ai.cpp` lines 550–568) is the engaged check: the AI is engaged, or `GetBattleTarget()` is set, or `PNotorietyContainer::hasEnmity()` is set, or a living mob within threat range (40) already has this character as its battle target. Empty notoriety returns immediately (`notoriety_container.cpp` lines 75–97). Aggro sets the mob's battle target before anyone is on the hate list (`attack_state.cpp` sets it in `init`, and `CMobEntity::OnEngage` adds hate only when AlliHate is set). That last check is one walk per zone per module tick, shared (`bots.h` lines 302–332, `bot_module.cpp` line 741, `bot_ai.cpp` lines 110–175). A later bot in the zone looks the id up.

A solo who is idle, not under attack, with no focus order, no real player in the alliance, no party, no recruit, not on an endgame farm, not dropping a zone loop, and not an endgame bot while missions, hourglass, bags, or job unlocks are on, returns there (`bot_ai.cpp` lines 8687–8691). Packet drain is already done (line 7670). The stand is the same one the old idle return took: citizen pause, stop fishing and crafting, clear the path (lines 8654–8678). The old return is still there for everyone else (line 8911) and uses that same stand.

Everyone else still runs the rest of `think`, including the aggro scan. A party or a recruit does not skip it: a mob on a member is not this bot's hate list, and the scan is what makes a sitting leader stand and what stops a recruit-zone `travel` while a mob is on the bot. The solo return is the only skip. A mob outside threat range does not keep that solo awake, which is the same mob the scan would ignore.

A solo with a focus order does not take the early return, so an Absolute Virtue or Jailer of Love focus still reaches the virtue-back check. The scan already excludes those two.

Expected saving, from section 2, against the 543-bot log: the module average from about 65 ms toward about 15–25 ms when most bots are idle, if the mob walk and the party bookkeeping are most of the 0.11 ms per bot. Solos skip the per-bot walk. One shared walk per zone still records who the mobs are targeting. Party members still scan, which is the decision the skip was changing, and still pay the bookkeeping. A bot who is hunting does not take the return.

## A2. Camp cache

`findCamps` (`bot_world.cpp` lines 150–181) keeps one list per level for 60 seconds (line 142). The level is the band the function already used (minimum at least level−1, maximum at most level+2). Each `Place` carries its zone, so a later zone filter does not walk the mobs again. The walk order is unchanged. An empty list is kept, so a level with no camps is not walked again for that minute. A clock step backwards rebuilds the list (line 155).

Callers share that list: `spotsFor` (`bot_world.cpp` line 91), `pickPartyCamp` (`bot_ai.cpp` line 1741), `seekPrey` (line 2415), `roamStarting` (line 4172), and `campZoneNames` (`bot_world.cpp` line 183). `spotsFor`'s fallback walk, the one used when the band is empty, is still uncached (lines 106–122).

Expected saving, from section 2: the 300 ms-class `findCamps` spike named in `JOB_U_NOTES.md` goes away. One walk per level per minute, shared, instead of one walk per leader and per prey look. The average barely moves.

## What section 2 leaves for later

Section 2 does not mark another row as a same-decision lookup. These stay later jobs:

- One navmesh budget shared with routes (A3). The existing 8-plans / 2 ms cap was not changed.
- Stagger of the heavy tail.
- Bot-only zones skipping PC packets (A4).
- LOD when no real player is in the zone.
- Batching level-up `SaveCharExp`.

## pos_y

The soak failure is `SendToZone`: the statement includes `pos_zone`, and `chars.pos_y` is `float(7,3)`, so NaN, inf, and any |y| above 9999.999 fail the UPDATE (`JOB_JP2_NOTES.md`). `positionOk` is unchanged: finite, and inside ±100000. A write into `chars` uses `charsPosOk` (`bots.h` line 1638, `bot_ai.cpp` line 6678): finite, and |v| <= 9999.999 on x, y, and z.

`travel` and `handoff` already call `keepPosition`. `placeAt` already refuses a bad spot. What was still unguarded:

- Zone-line landing. `tryCross` (`bot_route.cpp` lines 929–939) is the MV/WK3 line. `keepPosition` runs first, source `zone line`. The cross is refused, and the log is `bots: <name> zone line <tag> refused (bad position)`, when the landing was bad, the home point is unusable too, or the home point changed the destination. A substituted home point is not written into `loc.p`.
- `FollowPath` copies each waypoint's y onto the character (`pathfind_step.cpp`). GR shop walks, IQ bag trips, JU job walks, and MV/WK3 routes all step through `moveToward`. `followStep` (`bot_ai.cpp` lines 698–708) repairs after every `FollowPath`, source `path`. `StepTo` and `WarpTo` in `stepSafely` and `follow` repair as well, sources `navmesh`, `unstuck`, and `follow` (lines 752, 764, 773, 1041, 1051).
- Battlefield entry. `answerEntry` (`bot_ai.cpp` lines 1114–1120) and `sendRegister` (`bot_mission.cpp` lines 1020–1026) put a position into `EVENTENDXZY` before the packet. `keepPosition` runs first, sources `entry` and `battlefield`. A bad spot, or a home point that changes the zone, is not sent. JU mission battlefields go through `sendRegister`.
- `settle` returned immediately when x and z matched the last settle, so a bad y with the same x and z was kept. It now repairs first (`bot_move.cpp` lines 330–335), source `ground`.
- Home point. The server `HomePoint` copies `profile.home_point.p` and then calls `SendToZone`. `repairPosition` (`bot_ai.cpp` line 6722) logs a bad home point once, source `home point`. When x and z already fit the column it snaps to the navmesh, then the last settled spot, and uses the home point only after those. A home point that had to be repaired is not copied into `loc.p`. In the home zone the stored home becomes the spot the bot is standing on, so the next death does not land on the origin. Otherwise a bad axis is zeroed to fit the column and those coordinates are remembered and not copied. `think` calls it at the start of every bot, source `stood`, before a zone-out on a later tick can save the row.
- Logout. `repairPosition` runs before `persist::flush` and `SaveCharPosition` (`bot_module.cpp` line 2915), source `logout`.
- Login off the origin. A `homeSpot` that fails `positionOk` is not written (`bot_module.cpp` lines 2462–2464), source `home`. The row stays as it was.

`noteBadPosition` is still once per character per source string: `bots: <name> bad position <x,y,z> from <source>`.

## Review fixes

The idle return still stands a solo who is not under attack. It does not stand one a mob has already targeted. Nothing was committed. The game was not launched.

1. Aggro before hate. `underAttack` (`bot_ai.cpp` lines 550–568) now also checks a living mob within 40 whose battle target is this character. The ids are recorded by the first mob walk of the zone this tick (`bots.h` lines 302–332, filled from `profiledMobs`, cleared at `bot_module.cpp` line 741). A solo that a mob just aggroed no longer returns at line 8691 and stands in the hits. A mob farther than the scan's threat range does not change that return.

2. Party and recruit scan. `combatTarget` no longer takes a skip (`bot_ai.cpp` line 574, called at line 8694). The solo return is the only path that skips the walk. An idle party bot still finds a mob on itself or a member, so the recruit-zone block does not `travel` away mid-aggro, and a sitting leader stands when a mob is on a member.

3. Home point zone. `repairPosition` (`bot_ai.cpp` lines 6699–6740) copies `home_point` only when `destination` is the current zone. A Bastok home point is not written into a bot standing in Konschtat. The fallback is the nearest navmesh point, then the last settled spot when it is within 200 of this x/z, then a zero on only the bad axis.

4. Battlefield menus. `answerEntry` (`bot_ai.cpp` lines 1114–1120) and `sendRegister` (`bot_mission.cpp` lines 1020–1026) refuse the `EVENTENDXZY` when the spot was bad or `keepPosition` changed the zone. Those coordinates are not sent as the current zone's answer.

5. Zone line. `tryCross` (`bot_route.cpp` lines 930–939) returns `Cross::No` when the landing was bad or `keepPosition` changed the destination. The walk does not treat that as arriving on `hop.to`.

6. Battlefield register. `sendRegister` returns bool (`bot_mission.cpp` line 1015). The caller sets `trip.registered` only when the packet went out (lines 2197–2199). A refused spot does not leave the trip marked registered.

7. Idle profile. The idle number subtracts wall time already inside another section (`bots.h` `addIdleSince`, lines 222–231). A party span that contains a path span is one stretch, not added again as idle. The other sections still overlap each other.

## Review fixes, second round

1. Column limit. Fixed. `charsPosOk` (`bots.h` line 1638, `bot_ai.cpp` line 6678) is finite and |v| <= 9999.999 on all three axes. `keepPosition`, `repairPosition` (including the axis zeroing), `settle`, `tryCross`, `answerEntry`, `sendRegister`, the login `homeSpot` write, `placeAt`, `placeAtHome`, and character create all use it before a `chars` write.
2. Route y. Fixed. When x and z already fit the column, `repairPosition` (`bot_ai.cpp` line 6836) snaps to the navmesh, then the last settled spot, and uses the home point only after those.
3. Repaired home. Fixed. A home that failed `charsPosOk` is not copied into `loc.p` (`bot_ai.cpp` line 6771). In the home zone it is replaced with the spot the bot is standing on (`bot_ai.cpp` line 6742), so the next death does not use the origin. A home that had to be zeroed is remembered and still not copied, including from `keepPosition`.
4. Position update. Fixed. `repairPosition` sets `UPDATE_POS` when it changes `loc.p` (`bot_ai.cpp` line 6846), so the `settle` repair is sent to other clients.
5. Idle snapshot. Not a bug. Provoke, pull, and claim do not set a mob's battle target during `think`. The attack packet engages the bot, and a provoke only enters the ability state; enmity and claim are applied on the ability's later update. The mob's own battle target is set on its controller tick inside `ZoneServer`. That job does not run inside the bot tick (`bot_module.cpp` `tick` is one synchronous call). `tapMobAggro` can set a target, and it runs from the position packet, which bots do not send. The snapshot taken by the first mob walk of the tick stays true until the tick ends.
6. Zone-line log. Fixed. `refused (bad position)` is logged once per character per line tag (`bot_route.cpp` line 939).
