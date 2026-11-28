# JOB_TK notes

sync8 (`34074ec`) against sync7 (`dec0a16`). The hour report was about 75 ms per tick at 562 bots, then about 220 ms at 575 (hour average 174, worst 742). The profiled buckets were about 28 ms, so about 190 ms sat outside them. These numbers are estimates from reading the code at 575 bots with the zones that population keeps loaded. Nothing was compiled. The game client was not launched. `settings/bots.lua` was not touched. Nothing was committed.

The mob snapshot is not rebuilt per bot. `profiledMobs` (`bots.h` lines 384–407) walks a zone once per module tick and fills `mobAim` (`bot_ai.cpp` lines 195–214). `clearMobTargets` runs at the start of the tick (`bot_module.cpp` line 759). The unprofiled time was new walks that never went through that snapshot, plus one quadratic pass in `formParties`.

Buckets still overlap. A rest span that fills the snapshot also counts as mob. Body is think time no other span took. They will not add up to the tick average.

## 1. Harem death scan — about 80–150 ms every tick

`noteDeaths` (`bot_harem.cpp` line 727), called once per tick from `haremTick` (line 1000) while `HAREM_NM` is on. It used to `GetZone` every NM zone in the 235-row table (`bot_harem_data.h` line 31) and, for each loaded zone, allocate and set-insert the folded name of every live mob. That scales with how many zones the 575 bots have loaded, which is why the tick climbed with the online count and not with the 14 harem bots.

A death now waits up to 3 seconds. The scan runs on that interval. Each zone is matched against the folded NM names for that zone (`wantedByZone`, line 685) with `foldedEqual` (line 704), which does not allocate. Only a name that is actually an NM is inserted. The death-window logic below the scan is unchanged. Unloaded zones are still skipped, so a mob in a zone this process has not loaded is not a death.

## 2. Party grouping — about 20–40 ms of the average, and the 742 ms worst

`formParties` (`bot_module.cpp` line 1531) runs every 4 seconds (`kGroupingInterval`, line 52, call at line 962). `HAREM` makes `anyCohortOn()` true, so `sameSide` used to `find_if` the whole online list for every candidate of every recruiter. That is recruiters × candidates × 575. One of those ticks is the worst sample. Spread over the 4 second gap it is about 20–40 ms of the minute average.

One `std::map<uint32, uint8>` (`sideOf`, lines 1639–1655) is built once per pass. A missing leader still fails the check, which is what a miss in the old scan did.

## 3. Rest-rule mob walks — about 30–80 ms while people are fighting

`partyFighting` (`bot_ai.cpp` line 1898) and `targetedInFight` (line 2039) each called `ForEachMob` and, in the party case, `withTrusts` (`bot_combat.cpp` line 2822) per mob. Neither walk was inside a profile span. A tick with many casters sitting or many fight-rest checks paid a zone walk per bot. Idle ticks pay almost none of this, which fits a steady ~220 ms once the population is up and fighting, on top of the death scan that always ran.

Both now use the snapshot. The first lookup in a zone still does the one profiled walk (the mob bucket). Later bots are a hash lookup. `partyFighting` calls `withTrusts` once per resting bot, not once per mob, and checks that bot's own trusts without the vector.

The old walks also required `PAI->IsEngaged()`. The snapshot still records any living mob with a battle target for `mobTargetsChar` (aggro before hate). `partyFighting` and `targetedInFight` read a second set, filled only when that mob is engaged, so a mob that is walking in, or has dropped out of Attack and still holds a target, does not count.

`inParty` (line 664) used to build that same vector for every mob on the combat walk, which is inside the existing mob bucket (about 20 ms, so this part is a few ms of that, not of the missing 190). It now matches `withTrusts` by pointer: this character, this character's trust (`PMaster == PChar`, including a solo), a member of this party, or a trust whose master's party is this party.

## 4. Harem hunt pick — about 20–60 ms while a leader has no hunt

`Hunt.index` defaults to `0xFFFF`. A failed `pickIndex` (`bot_harem.cpp` line 833) erased the hunt, and the next tick default-constructed another empty one, so a leader with nothing to hunt called `pickIndex` every tick. Each fitting NM called `sightOf` (line 212), which walks that NM's zone and folds every mob name, and a king also calls `kingDue` (line 328), which is two `GetServerVar` queries (lines 344 and 353). `GetServerVar` always hits SQL and is not a `db::preparedStmt`, so it never entered the db bucket. A few leaders and a lot of loaded zones is tens of ms, every tick, until a hunt sticks.

`haremSteer` (line 1168) now picks at most every 3 seconds. On the in-between ticks it still walks home when it is not in a fight and not already in the cohort home, and it does not scan. `pickIndex` keeps each `sightOf` answer for 2 seconds, keyed by the NM and the character, because the claim flag depends on who is looking. `haremSteer` reads a live sight on every tick of a hunt, so a kill, a pop, or a claim is not held for that cache. A king query only happens on a real pick.

The era lua probe in `haremTick` (line 938) was already once, then never again. `askPlayers` runs on a successful pick, not every tick.

## 5. Beadeaux fact cache — a few ms

`nextFact` (`bot_mission.cpp` line 809) checked the 30 second cache only after reading both Beadeaux quest bits and both charm and shell counts. Those four reads ran on every call, including steps that do not use them. Mission peers call this from the trip walk every tick.

A cache hit returns immediately when its stored gate is below 8 and the chain has no Beadeaux step (gate 8–10) earlier than that step. A later step, a miss, or a bead step re-reads the four values at most every 2 seconds, and skips `nextFactRaw` when they have not changed. A mission or status change still expires the slot at once.

## 6. Weapon bag scan — about 1 ms, left on the same schedule

`holdForWeapon` (`bot_gear.cpp` line 2370) calls `ownedMain` (line 2408) every tick for a weaponless solo, before the one-minute shop clock (line 2414). `ownedMain` (line 1256) walks bags. `shopCheapWeapon` (`bot_shop.cpp` line 1052) walks the vendor table, but only when that clock is due. `considerWants` (`bot_ai.cpp` line 8651) sets its own clock to 5 minutes (line 8670) before it does real work. `shopCheapArmour` (line 1129) is once per bot. This is not the missing 190 ms. The calls were not slowed down. They are in the gear bucket so the next hour report shows them.

## Checked, and not this cost

- `prepareGoals` runs only when `goalsOn()` (`bot_ai.cpp` lines 10910–10912). With GOALS off, `goalUnlockRuns` and `goalMissionRuns` return on the first line (`bot_goals.cpp` lines 806–825). No ladder and no SQL.
- `subjobWalk` returns immediately when `SUBJOB_QUEST` is off (`bot_mission.cpp` line 5362).
- `charsPosOk` (`bot_ai.cpp` line 7793) is three comparisons. `scrubPosition` is already gone. `repairPosition` returns as soon as the live position fits the column (line 7874).
- `zoneLoopBlocked` (line 1246) is a short hop list per character. `pairedArrival` (`bot_route.cpp` line 630) is one edge lookup. `resume` is already the route span (line 651), and that bucket was 0.0.
- `playerLeadOf` queries only when the party has no leader, and the row is cached for 5 seconds. The query is now inside `BotDbTimer` (`bot_ai.cpp` line 9258), so it shows up in db.

## Profile buckets

New parts, appended so the old indexes stay (`bots.h` lines 71–86). The minute line lists them (`bot_module.cpp` line 782):

| Bucket | What it covers |
| --- | --- |
| rest | `rest` and `restInFight` (`bot_ai.cpp` lines 1947 and 2064), including the snapshot lookup |
| harem | `haremTick` (line 933) and `haremSteer` (line 1129): the death scan, a hunt pick, and zone sight |
| gear | `ownedMain`, `wearOwned` (`bot_gear.cpp` lines 1258 and 1453), `shopCheapWeapon`, `shopCheapArmour` (`bot_shop.cpp` lines 1054 and 1131) |
| body | `think` time no other span took (`bots.h` line 280, started at `bot_ai.cpp` line 9589). `standIdle` records idle from after `repairPosition` instead, so the once-per-tick upkeep above that clock is not idle |
| upkeep | `reviewJob` through `linkshellUpkeep`, before `think` (`bot_module.cpp` lines 1068–1126) |
| meet | `formParties` (line 1533). The minute average is about a quarter of the grouping tick, because the pass is every 4 seconds |

Idle stays the stand path only. A bot who keeps going used to add nothing, which is why idle was 0.0 while most of the tick was invisible. That stretch is body now. A span nested in another of a different part still counts in both. The six new names plus the old seven should cover the per-bot loop, the harem pass, and the grouping pass, which is the work that was outside the old profile.

## Review fixes

- `bot_ai.cpp` rest rule: fixed. The mob snapshot now also records who an engaged mob is targeting, and `partyFighting` and `targetedInFight` use that set, so a mob that only has a battle target no longer counts as the party fighting.
- `bot_mission.cpp` `nextFact`: fixed. A gate below 8 returns immediately only when no Beadeaux step (gate 8–10) sits earlier in the chain. A later step or a miss rechecks the quest bits and the charm and shell counts on the 2 second clock.
- `bot_harem.cpp` `sightOf`: fixed. The 2 second cache is only used from `pickIndex`. `haremSteer` reads a live sight every tick, so a kill, a pop, or a claim is not delayed.
- `bot_harem.cpp` / `bot_mission.cpp` maps: fixed. The sight cache, `nextPick`, and the `nextFact` slots drop entries older than their hold when they are next touched, so a leader or a character who has gone does not stay in the map.
- `bot_ai.cpp` idle bucket: fixed. The body gap still starts at the top of `think`. `standIdle` starts its idle clock after `repairPosition` again, so `flushInteractions`, `lootPassCensus`, and that repair are not idle time.
