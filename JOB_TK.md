# Job TK: sync8 tripled the tick time — find and fix it (2026-11-28)

This worktree is exactly sync8 (`34074ec`), the build now on the test server. The test server's hour report:
- Under sync7 (`dec0a16`) the bot tick averaged **about 75 ms with 562 bots online**. Under sync8 it is **about 220 ms with 575 online** (hour average 174, worst 742). The limit is 400 ms (the logic tick), and the soak guard backs off at 1500.
- `TICK_PROFILE` is on. Its buckets explain only about 28 ms: mob 20, db 3.5–7, path 2–3, settle 0.7, party 0.4, idle 0.0, route 0.0. **About 190 ms per tick is outside the profiled spans.**
- Tick lines: 23:40 42.5 avg / 28 online, 23:50 144 / 302, 00:00 302.5 / 575, then about 220 steady. So it scales with the number online: about 0.35 ms per bot per tick, against about 0.13 under sync7.
- The soak has these on: everything sync7 had, plus HAREM and HAREM_NM (14 online), MISSION_BEADEAUX, the rest rule (RS), the PB party bands (21 'heads to Selbina' and many 'heads to Lower Jeuno' in the hour), EQ (40 weapon buys), FP, WK4, AS. FRESH_START, GOALS and SUBJOB_QUEST are off.

## What to do
1. Diff `dec0a16..34074ec` (`git diff dec0a16 HEAD -- '*.cpp' '*.h'`) and find the code that now runs **per bot per tick** (or per bot × per other bot, or per bot × per vendor/mob/spell) that didn't before, and sits outside the tick-profile spans. Likely suspects to check first, without assuming:
   - EQ: `holdForWeapon`, `considerWants`, `shopCheapWeapon`/`shopCheapArmour`, `ownedMain`/`ownedForSlot`, `wearOwned`: vendor or bag scans every tick.
   - RS: `healWake`, `willRest`, `targetedInFight`, `partyFighting`: zone mob scans per bot.
   - PB: `partyMeetFor`, `onPartyMeet`, `formParties`: band and zone scans.
   - HA: `haremTick`, `kingDue`, `eraRead` probe script, `askPlayers`.
   - FP: invite backoff maps, `charsPosOk`/`scrubPosition` per path step.
   - WK4: `zoneLoopBlocked`, loop pair maps, `walkZoneHeld`, `pairedArrival`.
   - SA: the snapshot cache invalidation (is it rebuilt per bot instead of per zone per tick?), `repairPosition` per step.
   - GB: `prepareGoals` and the goal gates (`goalUnlockRuns`, `goalMissionRuns`) when GOALS is off. Do they still run a SQL query or a ladder build?
   - BQ: `nextFact` with the cache disabled on Beadeaux steps.
   - Any new `db::preparedStmt` on a per-tick path.
2. Fix the costs: throttle (once per few seconds per bot), cache per zone per tick, or move work out of the hot path. **Don't change behaviour** except for timing that a player can't see (a check every 2–5 s instead of every 400 ms is fine).
3. Add tick-profile spans for whatever was missing (so the profile covers at least 90% of the tick), with new bucket names in the minute line.
4. Write `JOB_TK_NOTES.md`: each hot spot found (file:line, why it's hot, estimated ms per tick at 575 bots), the fix, and the new profile buckets. Rank by cost.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result.
