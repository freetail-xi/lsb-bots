# Job NP notes

Presence-aware pool cap, a slower think away from real players, and path-budget order. All three stay off unless the settings below are set. `settings/bots.lua` was not edited. The example file documents the keys.

## Settings

| Setting | Default | Off means | Suggested on the test server |
|---|---|---|---|
| `EMPTY_MAX_ONLINE` | 0 | Cap stays `MAX_ONLINE`, including while `KEEP_ONLINE` holds an empty server | 150 |
| `AWAY_THINK_EVERY` | 1 (0 is treated as 1) | Every bot calls `think()` every logic tick | 4 |
| `MAX_ONLINE` | unchanged | The cap while a real player is on | 700, then 900 if the worst minute stays under about 200 ms |
| `PATH_BUDGET_MS` | 0, unchanged | Navmesh queries are not ordered or capped | Leave the value you already run. While it is above 0, bots in a real player's zone take their queries first |

`EMPTY_MAX_ONLINE` applies only while `KEEP_ONLINE` is on, a real player has been seen, and `LOGOUT_GRACE` has passed since the last one. A non-zero `MAP_CAP` (or `MAP_CAP_<port>` in split mode) still replaces either cap, same as it replaces `MAX_ONLINE` today. Both numbers go through `localOnlineCap()`, so a split still takes its zone share of whichever cap is in force.

Going down uses the existing over-cap logout: one free bot a second, parties, Sages, pilots, shell leaders, and citizens spared until the free bots are gone. Going up uses `LOGIN_INTERVAL`. Cohorts stay beside the cap.

`AWAY_THINK_EVERY` N: a bot in a zone with no real player calls `think()` when `charId % N == logicTick % N`. These still think every tick: a bot in a real player's zone, in a real player's party or alliance (`withPlayer`, `playerFollowParty`, or `partyHasRealPlayer`), helping (`helpMob`, a hunt-help row, or a live raise call), a Sage, a pilot with an ask in flight or an invite answer unfinished, a bot that is zoning (`charZoning`: no zone, Disappear, Shutdown, or `requestedZoneChange`), in a cutscene, charmed, or missing a pathfinder, and a fishing bite or minigame (trip phase 1 or 2). An engaged bot away from players thinks every `min(N, 2)` ticks. The core AI keeps auto-attacking between thinks. A skipped tick still does zone-in, the logout queue, session end, and `drainIfQuiet`, and it still runs settle and the module upkeep (job review, prepare, wear, sort, restock). Those are not inside `think()`.

## Why those numbers

The test server is one map with `KEEP_ONLINE`. At about 850 online the worst minute tick was about 500 ms and the average was 41 ms, which is why `MAX_ONLINE` was cut from 921 to 400. The watchdog is 2 seconds. The average is about 0.05 ms per bot. The 500 ms tick is a pile-up, about twelve times the average, not a steady 500 ms of work.

The logic tick is 400 ms. `AWAY_THINK_EVERY` 4 thinks an away bot every 1.6 s, staggered by character id, so each tick runs about a quarter of the away thinks. Engaged away bots stay on an 800 ms cadence. If a player zone holds a few dozen bots and the rest are away, 700 online is on the order of 200 to 300 full-rate thinks, under the 400 that already run at full rate, and the stagger keeps those thinks from landing on one tick. Cohorts, Sages, pilots, shell leaders, and citizens sit beside the cap, so the process total is higher than 700. Do not put 921 back on the first step. If the minute line's worst stays under about 200 ms and `near` is the small slice, try 900.

150 while the server is empty is about 40 full-rate thinks at N=4, enough for quests and leveling, and the drop from 700 is one logout a second (about nine minutes), not one tick. N=8 would leave ordinary wall-clock actions up to 2.8 s late. The fish failure reel can be 3 seconds, and several combat throttles are 3 seconds, so 4 is the step that still finishes those on the next think without a special case. Bite and minigame already think every tick.

Upkeep (review, prepare, wear, sort, restock) still runs every tick, on the 2 second spread it already has. If `away` falls and the average does not, that upkeep is the new floor, not think.

## Timers checked

Wall-clock timers inside `think()` fire on the first think at or after they are due. An away bot is late by at most `(N-1)` logic ticks (1.2 s at N=4). An engaged away bot is late by at most one tick (400 ms).

- `throttle()` cooldowns, including the 3 second attack retry and the 6 second battlefield entry. `entryTries` increments on that 6 second clock, not once per think.
- `meshDue`, one navmesh query a second. A defer still retries next think, because the clock is stamped only after a query runs.
- Follow repath every 2 seconds, and `leaderMovedAt` / `kSettleTime` (2 seconds) for "the leader has stopped".
- Fishing `trip.next`. Phase 1 (bite) and phase 2 (minigame) think every tick, so the hook check and the reel are not delayed. The walk and the pause are 6 to 10 seconds.
- Crafting: the 15 second synth gap and the pause clock. A late think waits for the animation the same way.
- Charm refusal window, 800 ms (`bstCharmAt`). Engaged bots think every `min(N, 2)` ticks, which is the same two ticks that window was written for, when the logic tick is 400 ms.
- Emote replies (0.8 to 3 seconds). A late emote is still the same emote.
- Invite decline hold, 30 seconds.
- The minute and hour censuses at the top of `think()` (interactions, loot pass, events, path, zone-loop). They compare a `time_point`. A tick where every away bot skips still runs them if any bot thinks, and a Sage or an engaged bot usually does.
- Module upkeep clocks (`routineAt`, `wearAt`) are outside `think()` and still run every tick.
- `walkNearPlayer`'s 500 ms cache is on the core pathfinder, not on `think()`.

Nothing in `think()` was found that counts "one call equals 400 ms". `bstCharmHold` is a wear skip, and wear runs in upkeep.

## Log lines

Cap switch, once, when the number actually changes:

```text
bots: pool cap 150 -> 700 (player on)
bots: pool cap 700 -> 150 (player off)
```

The numbers are what `localOnlineCap()` returned (the split share, when split mode is on). A settings edit that does not flip empty against full does not print this line.

With `TICK_PROFILE` on, the existing minute line gains `near` and `away` at the end (milliseconds of `think()` per tick, in a real player's zone, and everywhere else). Skipped thinks add nothing. With the profile off there is no extra clock read, and that line is unchanged.

Unchanged, and still the ones to watch: `bots: tick ... ms average, ... ms worst`, and `bots: path budget: N queries, M deferred` while `PATH_BUDGET_MS` is on.

## What I could not verify

No client and no live server. Not watched: a real cap switch, the one-a-second drop, a fight at `min(N, 2)`, or a fishing reel. The 700 / 150 / 4 guess is from the 850-online minute (average 41 ms, worst 500 ms) and from this job slowing `think()` only. It does not know how much of that 500 ms was one path query or a login prepare.

A pilot with no decision pending thinks on the away cadence, so `keepHunt` and a new stop (death, bag full) wait until that bot's next think. An ask in flight, a stop already flagged, or an invite answer still thinks every tick.

`ACTIVE_EVERYWHERE` does not force every-tick think. An empty zone is still away. Set `AWAY_THINK_EVERY` to 1 to measure the full cost.

With `QUIET_ZONES` off, a skipped think does not drain the packet list. Those packets wait for the next think. With `QUIET_ZONES` on, the skip calls `drainIfQuiet`, same as a queued logout.

A cold start that has never counted a real player keeps `MAX_ONLINE`. The bot tick starts from a real player's zone-in, and that tick's session count sets `lastRealPlayer_`. The empty cap applies after that player is gone and `LOGOUT_GRACE` has passed. See self-review.

## Self-review

Bugbot, uncommitted diff: one finding kept. `thinkThisTick` only forced a think when `loc.zone` was null, so an away bot on the way out (Disappear, Shutdown, or `requestedZoneChange`) could skip the zoning cleanup at the top of `think()`. Fixed: that test is `charZoning()`. The validator dropped two other Bugbot findings before they were shown.

bot-reviewer: two findings.

- `raiseCallPending` was only `gRaiseCalls.contains`. A call `think()` never reaches (the reviewer named a cohort home-city return, a cutscene, and death) stayed forever, so that bot never took the slow cadence, including after the 10 minute `until`. Fixed: `raiseCallPending` now drops a call on the same checks as `raiseCallFor` (time, missing body, zone, already raised) and returns false. A live call still thinks every tick.
- The reviewer wanted the empty cap whenever `KEEP_ONLINE` is on and no player is counted, including when none has ever been seen. Not changed. The job says past `LOGOUT_GRACE`. The tick does not run until a real player zones in, and the presence check on that tick counts `accounts_sessions` before the cap is chosen. Treating "never seen" as empty would also drop the cap if that first count missed the session row, and it would log `player off` before anyone had been on. After a player has been on and the grace ends, `noteEmptyHold` is set and the cap switches.

Also checked on this diff: `fishing` uses `has_value()`, `PAI` is tested before `IsEngaged`, no local named `stand`, no entity pointer kept across ticks, `EMPTY_MAX_ONLINE` and `AWAY_THINK_EVERY` use `settingOr` with one default each (the think interval is memoized per tick), the path-budget order is indexes taken before the loop and the loop does not insert or erase `online_`, and with the new settings at their defaults the cap, the think decision, and the bot order are the ones the server already had.

Rebuilt after those two fixes: `BUILD OK (lsb-bots-job-np): 33 bot objects compiled`. The log has no `error:` lines. Not committed.
