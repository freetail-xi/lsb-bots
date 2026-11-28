# JOB TK3 notes

sync11 (`269b675`). The sync10 soak at about 579 bots was **235 ms** a tick: prepare ~100 (WD), wear ~32, **body ~44**, **mob ~24**, gear ~35 (the same wear, counted twice; WD took wear out of gear). These numbers are estimates from reading the code at 579 bots. Nothing was compiled. The game client was not launched. `settings/bots.lua` was not touched. Nothing was committed.

Body is still think time no other span took. The seven new names overlap that time when the think gap is kept. They do not take the cover, so the old body figure stays comparable. An idle think claims the gap, so packets, lead, and checks still record while body gets nothing for that think. Chat also includes handleChat, after the think loop, which was never in body. A mob walk that happens inside combat is in both. They will not add up to the tick average, and they can add up to more than body.

The mob list is one walk per zone per module tick. `clearMobTargets` (`bot_ai.cpp`) still runs at the start of the tick. The first `profiledMobs` (`bots.h` line 759) fills `mobAim`: who is targeted, who is engaged, every mob pointer, and the short list of mobs that already have a battle target, are engaged, are claimed, or called for help (`noteZoneMob`, `bot_ai.cpp` line 261). Later bots read that list. The pointers are the live entities, so a position or a target read off a mob that was already on the list is current. A mob that had none of those marks when the zone was walked, and gains one later in the same tick, is on the list next tick. That is under the 400 ms logic tick.

## 1. Aggro scan — most of the 24 ms

`combatTarget` (`bot_ai.cpp` line 889) runs for every bot that does not stand idle. A bot in a party does not take that early return, so a camp full of parties paid a full zone walk per bot per tick, including ticks where nothing was fighting. At a few hundred bots and a hundred or two mobs a zone, that is the bulk of the 24 ms.

The same shape, while a fight is actually going:

- `findAdd` (`bot_combat.cpp` line 1092), `desperate` (line 2196), `strayMonster` (line 2652), `chasedOffTank` (line 3013)
- `partyMobs` (`bot_pull.cpp` line 189), and the link scan on the way back to camp (line 1719)
- `scrollThreatened` (`bot_ai.cpp` line 9870) and `calledMob` (line 10459). Those two used `ForEachMob`, so they were body, not mob. A scroll read or a help call, not every tick.

Each of those now reads the short list. A quiet zone is an empty list after the one walk. A fight scans the mobs that are already in one.

## 2. Pull neighbor check — a few ms while parties are pulling, and the spike

`pickTarget` (`bot_pull.cpp` line 690) walks the zone for a puller who is waiting, and for each candidate it walked the zone again to see if another mob stands within 8 yalms. The inner walk did not stop at the first neighbor. One puller, a camp of 150 mobs, and a few dozen candidates is tens of thousands of visits. Spread across the pullers who search on the same tick, that is a few milliseconds of the average and the ugly tick.

The outer walk is the stored list. The neighbor check walks that list and stops at the first one. The mob it would have taken is the same one.

## 3. Charm link check — inside the mob bucket when a beastmaster looks

`linksNearPlayer` (`bot_bst.cpp` line 163) is called from `charmSafe` for every mob `pickCharm` (line 283) considers. Each call walked the zone. That time sat inside `pickCharm`'s mob span, so it was part of the 24 ms on a tick where beastmasters were choosing, not a steady cost every tick.

It reads the stored list, stops once it has both a linked neighbor and a player, and keeps that yes or no for the mob until the next module tick. A player who walks into the link radius is seen on the next tick.

## 4. The other per-bot walks — the second bot was paying for the first

These only needed the mob list the first walk already built. Each one used to walk the zone again:

- hunt and crowd: `huntTarget` (`bot_ai.cpp` line 2057), `crowdSnap` (line 1933), `huntCamp` (line 5504), the solo and farm spot walks (lines 5627 and 5714)
- camps: `noteSeen` (line 2999), `pickTableCamp` (line 3138), `pickSoloCamp` (line 4359), `farmIndex` (line 4687)
- pull reports and the "why nothing" counts (`bot_pull.cpp` lines 749, 1045, 1094, 1192, 1430)
- `nearbyMonsters` (`bot_chat.cpp` line 1071), `crowded` and the farm pins (`bot_eg.cpp` lines 375 and 399)
- mission picks (`bot_mission.cpp` lines 3636, 6162, 7083)
- starter and home spots (`bot_world.cpp` lines 119, 365, 791)
- harem name scans (`bot_harem.cpp` lines 250, 367, 453, 867). `namedUp` and `longDue` stop at the first match. `sightOf` and the death scan still look at every name, but they do not walk the zone a second time in the same tick.

The first look in a zone is still the mob bucket. The filter that used to run inside that walk (distance, level, a name compare) now runs on the stored list, in whatever span called it. On a hunt tick that moves a little time from mob into activity, which body still includes. The pet despawn in `bot_module.cpp` (line 765) still walks the live list. It is clearing hate, not reading a snapshot.

## 5. Party and leader — a small steady cost, and the name copy

`lookAlliance` (`bot_ai.cpp`) walked every member of the alliance for every bot in it, every tick. The answer is kept for that alliance id and that zone until a bot joins, leaves, or is kicked, or the think ends. A bot in another zone still walks, because the event mob depends on where the asker is standing. With the alliances this population actually forms, this is under a millisecond to a few milliseconds, not the 44.

`notePlayerFollow` (line 10858) called `playerLeadOf` every tick. That copies the leader's name even when this bot is already following that party and the leader is still in the member list. It returns before the copy in that case. A leader who has left the list still takes the old path, including the query when the pointer is gone.

The rest of the 44 ms is the think itself: the party and invite checks, the mission and hourglass gates, follow, and the idle decisions. Those were not a second zone walk. The new spans are there so the next soak shows which block it is. Nothing in them was slowed except the alliance answer and the leader-name copy above. A check that already waited seconds (`considerWants`, the hunt clock, the camp depart clock) was left on that clock.

## Profile buckets

New parts, appended so the old indexes stay (`bots.h`). The minute line lists them after navq (`bot_module.cpp`). navq prints its milliseconds, then the query count: `navq <ms> ms (<n> queries)`.

| Bucket | What it covers |
| --- | --- |
| pkt | the packet list at the top of `think` |
| lead | party, leader, and invite logic, from `lookAlliance` through `notePlayerFollow` |
| activity | the supply, scroll, and activity choice at the end of `think`, including the hunt when that bot reaches it |
| combat | choosing the fight target (`combatTarget` and the Sky, Sea, and Dynamis filters on it). The zone walk, when this bot is the first in the zone, is also mob |
| checks | the two idle-stand decisions |
| chat | a chat packet inside `think`, and `handleChat` after the think loop. `handleChat` is not inside body. The packet part is, on a think that keeps the gap |
| cohort | the harem steer and the two walks home. The steer is also harem |

Body is still the part of `think` no other span took. On a think that keeps the gap, body includes these seven. An idle think claims the gap, and handleChat records chat outside it, so the seven can add up to more than body. Mob is still the zone walk, once per zone per tick instead of once per bot.

## Review fixes

- `lookAlliance` (`bot_ai.cpp`): fixed. The memo is keyed by alliance id, and a join, leave, kick, or breakup clears it and this bot's copy once that packet has run.
- `linksNearPlayer` (`bot_bst.cpp`): fixed. The per-tick cache is keyed by the mob pointer, so two instances that share a mob id do not share an answer.
- `snapshotMobs` and `snapshotHot` (`bots.h`): fixed. They hold a reference to the stored list. The comment now says why that reference stays valid.
- Profile buckets (`bots.h`, these notes): fixed by saying what they include. An idle think still records packets, lead, and checks while body does not, and chat includes `handleChat` outside think. The spans are unchanged.
- `lead` span (`bot_ai.cpp`): fixed. The span is `leadSpan`, so it does not shadow `playerLeadOf`.
- Minute line (`bot_module.cpp`): navq prints `navq <ms> ms (<n> queries)`. The query count is no longer the number in front.
