# Job TK4 notes

Per-bot scans of every bot, recruit, outing, camp, claim, or zone population are now id or zone lookups. Behaviour is the same. Indexes store ids, or a `Bot*` that `clearLootBots` drops at the end of the tick. No entity pointer is kept across ticks.

Costs below are comparisons or visits, not milliseconds. "Per think" means once for each online bot on a logic tick. 3,000 is 9× a 1,000-bot n² term.

## Minute line

`TICK_PROFILE` still prints the old buckets. `activity` now has four pieces in parentheses:

`activity {:.1f} (roll {:.1f} camp {:.1f} spot {:.1f} errand {:.1f})`

`roll`, `camp`, `spot`, and `errand` do not take the cover, so `body` still includes them and stays comparable with the old minute line. Nested spans of the same part count once. `activity` still includes whichever of these run inside the free-bot activity span. `camp` and `spot` also record picks outside that span (party camps, a hunt looking for a spot). `errand` is the want, bazaar, and shop-sell checks, which run inside that span.

| Bucket | What it clocks |
| --- | --- |
| roll | `adjustedWeights`, `rollActivity` |
| camp | `freeSoloCamp`, `pickSoloCamp`, `pickTableCamp`, `pickPartyCamp`, `bestRemoteCamp` |
| spot | `pickFarmPlace`, `pickWater`, `beginGuideFish`, `pickSynth`, `pickHelm`, `supplyHelmSpot` |
| errand | `considerWants`, `bazaarPreferSell`, `shopSellIfNeeded` |

## Replaced scans

### `missionBot` — `bot_ai.cpp:9206`

Was a walk of `gOnline` on every call. Loot, invites, cohort, and mission code call it a few times per think. About 4×n×n char-id comparisons: ~4×10⁶ at 1,000 bots, ~3.6×10⁷ at 3,000.

Fix: `unordered_map` from char id to `Bot*`, rebuilt in `setLootBots` and again if the vector's `data()` or `size()` changes. Lookup is O(1). The pointers are cleared in `clearLootBots`.

`lowestLotter` (`bot_ai.cpp:9077`) used the same walk once per pool member. A full tick of lots was on the order of parties × pool size × n (~10⁶ at 1,000, ~10⁷ at 3,000). It now uses that map.

### `helpersOn` — `bot_ai.cpp:12268`

Was a walk of `gOnline` for `helpMob == mobId`, excluding self. A fighting bot that considers a call does this. If every bot did, that is n²: ~10⁶ at 1,000, ~9×10⁶ at 3,000. Calls are rarer than that (only a mob that asked for help).

Fix: a count per mob id, rebuilt with the bot index and updated in `setHelpMob` (`bot_ai.cpp:8947`) when help starts or stops. Self is subtracted from the count. O(1).

### `partiesCamping` / `campBlocked` — `bot_pull.cpp:1377` and `bot_pull.cpp:1350`

`freeSoloCamp` (`bot_ai.cpp:4771`) and `pickSoloCamp` (`bot_ai.cpp:4794`) walk `camps::kCamps` (37 rows). Each row called `partiesCamping`, which walked every pull. `pickFarmPlace`, `pickTableCamp`, and `pickPartyCamp` did the same. A pick was about 37 × (parties) pull checks. Parties are about n/6, so one pick is ~6×10³ at 1,000 bots and ~2×10⁴ at 3,000. Rolls are every 3 minutes per idle bot, staggered, so this is not the whole `activity` number, but it was an n term on every pick. `campBlocked` was the same walk plus a distance test.

Fix: leaders indexed by camp zone, rebuilt when a pull is created, retargeted to another zone, camped, or dropped. A same-zone puller change does not rebuild. Lookups read the live `Pull`, so stage, mob, and camp position stay current. `partiesCamping` is the zone vector's size, minus one when the excluded leader's live pull is in that zone. `campBlocked` walks only the parties in that zone and still uses 40 yalms.

### `remoteGoing` — `bot_ai.cpp:2936`

Was a walk of every outing for each remote-camp candidate. Outings scale with parties that are heading out, so a pick was O(parties): a few hundred at 1,000 bots, about a thousand at 3,000, times the number of remote candidates.

Fix: same pattern as pulls. Leaders indexed by outing zone, rebuilt on assign and erase. Expired outings are skipped from the live record. `remoteGoing` does not erase them (`joinOuting` still does).

### `recruitNamed` — `bot_ai.cpp:12893`

The one-second miss cache is unchanged: a miss stays false for a second even if an invite appears. Hits used to scan every recruit leader and, through `missionBot`, every bot. Cohort home walks call this every think. A cold cache is leaders × n per call. A tick where every cohort bot misses is hundreds × n × n in the worst pile-up: ~10⁷ at 1,000 if a few hundred names expire together, ~10⁸ at 3,000.

Fix: a set of invitee names from online recruit leaders. Rebuilt when `setLootBots` runs, when a think-time invite list changes (`noteInvitesChanged`), and when a recruit row is added, dropped, or re-keyed (`noteRecruitChanged` marks the same set stale). A hit is O(1). The miss cache still runs first.

### `recruitFor` — `bot_ai.cpp:9809`

`recruitByLeader` was already a map. The miss path walked every recruit row to find this party or this leader. Party members call it from think. That is about n × (n/6) row tests per tick: ~1.7×10⁵ at 1,000, ~1.5×10⁶ at 3,000.

Fix: party id → smallest leader key, rebuilt with the zone index when a row is added, dropped, rekeyed, or has its party id or camp zone changed. The lookup is that key, or the leader's own key when it is smaller. If that row is not actually this party or this leader, the old scan still runs. Map order is unchanged, so the row is the one the walk used to return.

### `formParties` — `bot_module.cpp:2442`

Once per grouping pass, not every tick. Two n² (and one n³) loops:

- `held` (`bot_module.cpp:2588`) asked every recruit leader whether they would take this candidate, for every candidate of every party. About (n/6) × n × (n/6): ~3×10⁷ at 1,000, ~8×10⁸ at 3,000.
- The eligible walk (`bot_module.cpp:2802`) tested every online bot for every recruiting party. About (n/6) × n: ~1.7×10⁵ at 1,000, ~1.5×10⁶ at 3,000.

Fix: `held` uses `recruitLeadersIn` (`bot_ai.cpp:9506`), the leaders whose camp zone is the candidate's zone, then still reads the live row. Pool parties only consider bots standing in the camp zone or standing in or walking to that party's meet zones, in `online_` order (indices sorted). Keystone, Yamato, and Famiglia still walk the full list, because they invite an idle bot from any other zone. Char-id searches in the pass use a map built at the start. `pickRole` still sees candidates in `online_` order.

### `claimCount` — `bot_trade.cpp:249`

Was a walk of every claim. `pickWater`, `beginGuideFish`, and `pickSynth` call it per area, guild, or recipe. Claims scale with bots on a trip. One synth pick over a few dozen recipes was dozens × n: ~5×10⁴ at 1,000 claims, ~1.5×10⁵ at 3,000, and a tick of concurrent picks multiplies that.

Fix: a total per (kind, key) and a per-character count, so duplicates from `takeClaim` still count and `dropClaims` removes all of that character. `loadTradeData` clears both maps with the vector. `claimCount` is O(1) and still excludes self.

### Real players in a zone

`nearRealPlayer` (`bot_world.cpp:709`), `realPlayerAt` (`bot_world.cpp:729`), `leaveForPlayers` (`bot_world.cpp:750`), `playerFishingNear` (`bot_trade.cpp:2697`), `crowdSnap` (`bot_ai.cpp:1954`), and `walkNearPlayer` (`bot_move.cpp:80`) each walked every character in the zone to find the few who are not pool bots. `leaveForPlayers` is on the combat path (`body`). Fishing checks run on fishing ticks inside `activity`. A zone of 200 bots, checked by each of them, is 4×10⁴ visits; a zone of 600 is 3.6×10⁵. Spread across zones the constant is smaller. This is the part of `activity` that grows like zone population × fishers, and the part of `body` that grows like zone population × fighters.

Fix: one `ForEachZone` per tick collects non-pool char ids. Later checks walk that list and resolve each id with that zone's `GetCharByID` (the zone is fetched once per check). Cleared in `clearLootBots`, and again in `setLootBots`, so a list built by zone AI between ticks is not reused. A zone that is not loaded still makes `nearRealPlayer` return true, `realPlayerAt` return null, and `playerFishingNear` return false. Mog house, fishing, and distance are checked on the live character. Within a zone the id order follows `ForEachChar`, so the first matching player is the same one when the set has not changed this tick.

### Harem asks — `findAsk` `bot_harem.cpp:1161`, `haremExpects` `bot_harem.cpp:1356`

Each call walked every hunt's asks. Hunts are one per harem leader; asks are real players who were told. A think that checks expects for each harem bot was leaders × asks × leaders. With 50 leaders and 20 asks that is 5×10⁴ per such tick, and it grows with the harem cohort, not with the whole pool. Still a scan of the whole ask table per call.

Fix: char id → count of asks that are not a no, and folded name → the first leader still waiting (map order, same as the old walk). Rebuilt when an ask is added, answered, or the hunt is replaced or erased. `invitesRefused` is still checked live. `findAsk` still returns the ask inside that hunt, not a stored pointer.

### Harem alliance — `bot_harem.cpp:1581`

Once per hunt, not per tick. `ForEachZone` / `ForEachChar` walked every character and stopped after two invites. At 1,000 online that is ~10³ character visits per hunt start; at 3,000, ~3×10³. The order decides who the two invitees are.

Fix: at scan time, the zones that currently hold a cohort-4 party leader with five or more members and no alliance are collected from `tickBots()`. Other zones are skipped. `ForEachChar` order inside a visited zone is unchanged, so the first two who pass the level checks are the same people. If the tick list is not set, every zone is still walked.

### Pool row — `bot_module.cpp:2429`

`std::ranges::find` on `pool_` ran on regear (inside per-bot upkeep), catch-up, logout placement, and login. The pool is the full roster, not just who is online. One regear was O(pool): 1,000 or 3,000 comparisons. A tick where many bots regear multiplied that.

Fix: char id → index, filled when the pool is loaded. Level is written in place, so the index stays valid. A mismatch falls through as "not in the pool".

## Left as they were

### `countPoolMissionStep` — `bot_ai.cpp:9217`

Still a linear scan of this tick's bots. It runs when a pool errand bot considers a step, not on every think. One check is n comparisons (1,000 or 3,000). Caching it would be wrong: mission fact, act, job, and step change in many places, and a stale count would cap the wrong number of bots on a step.

### `noteLoopPair` — `bot_ai.cpp:1245`

Already one map increment. Nothing to index.

### `errandBusy` — `bot_ai.cpp:108`

Already a handful of field checks. It is not timed: the clock costs more than the check, and most callers are outside the activity span.

### `camps::kCamps`

37 rows. The n term was `partiesCamping` on each row, fixed above. Mob lists inside a pick are still read live so a spawn or death this tick is visible.

## Review fixes

- `bot_world.cpp` real-player list: fixed. `nearRealPlayer`, `realPlayerAt`, `leaveForPlayers`, `crowdSnap`, `walkNearPlayer`, and `playerFishingNear` take the zone once and resolve each id with `GetCharByID`, so a player who has left is not matched by their position in the new zone. `setLootBots` drops a list built by zone AI between ticks, so this tick collects again.
- `bot_ai.cpp` `recruitNamed`: fixed. `noteRecruitChanged` calls `noteInvitesChanged`, so a row added, dropped, or re-keyed later in the tick is in the invite-name set.
- `bot_world.cpp` `GetChar` cost: fixed by that same zone-local lookup. Each check walks that zone's character list per real player, not the map of every zone.
- `bot_ai.cpp` `errand` span: fixed. The span is off `errandBusy`. `considerWants`, `bazaarPreferSell`, and `shopSellIfNeeded` still time `errand`, and those run inside the activity span. The `bots.h` comment matches that.
- Invite edits that skipped `noteInvitesChanged`: fixed. `bot_module.cpp` (old-leader clear, beastmaster clear, short-party disband, `formParties` push, seeker queue), `bot_eg.cpp` (form, release, refill), `bot_chat.cpp` `queueOn`, and `bot_harem.cpp` `queueYes` each call it.
