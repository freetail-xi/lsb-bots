# Job LG notes

Could not compile here, and did not run a map with bots. Line numbers are this tree after the edit. Server paths are `..\freetail-server`.

The test server reads `settings/bots.lua`, not the example. Copy `LOGOUT_PER_TICK` and `LOGOUT_BUDGET_MS` into that file before testing. A missing key reads as 0 (`settings::get` logs once and returns `T()`). 0 is treated as the default (2 and 50), because 0 would leave the queue stuck and the bots online forever. An explicit 0 in the lua file does the same.

## Root cause

Each bot logout is a synchronous full save on the map main thread, and the old caps never wrapped `logout()` itself.

`bot_module.cpp` `logout` (2383) calls `persist::flush(PChar, IsLogout::Yes)` (`persist_batch.cpp` `persist::flush`, 136) and then `charutils::removeCharFromZone` (2392). That function flushes again when `shuttingDown == 1` (`charutils.cpp` 7699) and then `SavePlayTime`, `SaveCharStats`, `SaveCharExp`, `SaveEminenceData`, and `SaveLastLogout` (7700–7704). The crash report’s ~160 ms is one of those saves. One logout is two flushes plus those writes, with no yield.

Two call sites tried to pace that, and both only decided who was eligible. They still called `logout()` inline:

- Over-cap / empty server, old `bot_module.cpp` tick (~691): one `logout` per second.
- Session end, old tick (~754): one `logout` per tick (`endedSession`).

Anything that looped `logout()` ignored both. Two loops did:

1. `rotate` (old ~2242, now the enqueue is 2523). `count == 0` means every free bot (`!rotatebots` with no count, `BotsRotate`’s default). The loop called `logout` for each one before returning. A few hundred times 160 ms is well over 2 seconds on one main-thread turn. That is the shape of the crash (hundreds of logout saves, one tick).
2. The per-bot tick loop (old ~778, now 822–824). Every bot in `BLOWFISH_PENDING_ZONE` whose `enterZone` failed called `logout(bot, true)` in that same loop. `removeCharFromZone` sets `BLOWFISH_PENDING_ZONE` (`charutils.cpp` 7591) before the character is dropped. A wave of failed zone-ins saved every one of them before the next tick.

The empty-server branch itself was already one logout per second, so it cannot by itself be “hundreds of saves inside one tick.” It is the path that starts shortly after the last real player leaves (`LOGOUT_GRACE`, presence check every 5 s). It now queues every bot when the cap drops to 0, and the same drain runs the saves. The one-per-second pick was only a pace; who leaves is unchanged (everyone not in a cutscene, including citizens and party members; a bot already in `BLOWFISH_PENDING_ZONE` finishes that zone change first).

`think`’s idle cut (`bot_ai.cpp` 4878) does not log bots out and does not zone them. It clears the path and returns. `countRealPlayers` (`bot_pool.cpp` 635) is a session count used only to decide `wanted` / `target`.

`expireHandoffs` (`bot_pool.cpp` 520) deletes `accounts_sessions` for handoffs nobody claimed. It does not walk `online_` and does not call `logout`.

Bot sessions are not in `MapSessionContainer`. `login` builds a `unique_ptr<MapSession>` (`bot_module.cpp` 1864) and never calls `createSession`. `cleanupSessions` (`map_session_container.cpp` 190, every 5 s, `MAX_TIME_LASTUPDATE` 60 s) therefore does not flush bots when their fake socket goes quiet.

## Watchdog

`MapEngine::watchdogUpdater` (`map_engine.cpp` 319) runs on the main thread. Each time it runs it stores `watchdogLastUpdate_` and waits `kMainThreadBacklogThreshold` (200 ms, `map_constants.h` 60). If the main thread is inside a synchronous save loop, this task does not run.

`MapEngine::watchdogWatcher` (`map_engine.cpp` 333) runs on a worker. It reads `main.INACTIVITY_WATCHDOG_PERIOD` (`settings/default/main.lua` 331, default 2000). 0 is treated as 2000 ms (343). If `now - watchdogLastUpdate_` is at least that long, and `main.DISABLE_INACTIVITY_WATCHDOG` is false (330, default false), it logs and calls `crash()` (`utils.cpp` 873, null dereference) after 200 ms for the log to flush. Under a debugger it detaches instead of killing. The tasks are not started when `config_.isTestServer` (`map_engine.cpp` 293). The 2026-11-24 kill means that process had the watchdog on.

Default budget is 50 ms and at most 2 logouts per tick, against a 2000 ms kill. The budget is checked before each logout, so one logout may run past 50 ms (the two flushes) and the next waits. That stall is one save, not hundreds.

## Changes

`settings/bots.lua.example` 14–16. `LOGOUT_PER_TICK` default 2, `LOGOUT_BUDGET_MS` default 50.

`bot_module.cpp`

- 517–531. `LogoutWhy` / `LogoutRequest`. Reasons: over-cap, empty server, session, rotate, failed zone-in.
- 697–703. `drainTarget_` follows the cap. If a real player is back (`target != 0`), queued empty-server logouts are dropped (`cancelLogoutKind`).
- 716–754. Over the cap with players still on: still one free bot per second, non-citizen first, not in a cutscene, not a handoff that arrived in the last 60 s. That bot is queued, not saved here. Empty server (`target == 0`): every online bot is queued except a cutscene and except `BLOWFISH_PENDING_ZONE` (that zone-in still runs).
- 806–830. A queued failed zone-in does not call `enterZone` again. Any other queued bot skips `think` so the drain tick is the save, not another full pass over hundreds of bots. A failed `enterZone` is queued at the front with force.
- 845–850. A session that is over and `canEndSession` is queued. The “session is over” line is when it is queued. The 15-minute park is when the save runs (2342). The old one-per-tick flag is gone; the queue is the pace. Bots in a party, in combat, dead, or in a cutscene still wait.
- 916–920. A map handoff for a bot already queued to log out is put back, not run. If the logout is cancelled, the handoff is still there. If the logout runs, the next tick sees no character and drops it.
- 928. `drainLogouts` once per tick, after decisions and before the erase that drops null characters.
- 2146–2358. `enqueueLogout`, `drainLogouts`. At most `LOGOUT_PER_TICK` saves, and stop once `LOGOUT_BUDGET_MS` is spent. The rest stay queued. More than one waiting bot logs `bots: logging out <n> bots, paced` (2278). When the queue then empties: `bots: logged out <n> bots, paced, in <seconds> s` (2358). A single logout (the usual over-cap or one session) does not print those two lines.
- 2367. `logout` is only called from the drain. Same saves as before.
- 2430. The “N online” figure counts characters still in a zone, so two saves in one tick do not both report the old total.
- 2499–2523. `rotate` / `!rotatebots` queues the same free, non-citizen, not-in-cutscene bots. `count == 0` is still all of them. `nextLogin_` is still set so a replacement can log in as soon as a slot is actually free. `resting_` is set when that bot’s save runs. If they joined a party before the save, the rotate entry is dropped and they stay.

Who logs in or out is the same: grace, cap, rotate’s free-bot rule, session rules, citizens not rotated while players are on, citizens included once the server is empty. What changed is how many saves run on one tick.

While a bot is queued they do not `think`. On an empty server that is the whole population, so the drain ticks are short. They stand until their save. A real player returning cancels the empty-server queue and they act again.

## Shutdown

The module never hears a map shutdown. `CPPModule` has no shutdown hook (`moduleutils.h` 46–81). `MapEngine::~MapEngine` (`map_engine.cpp` 91) calls `MapSessionContainer::shutdown` (`map_session_container.cpp` 322), which only walks sessions in that container. Bot sessions are not in it. Zone destructors (`zone.cpp` 115) destroy entities and do not `persist::flush`. The watchdog path calls `crash()` and does not flush. `luautils::Terminate` (5202) does flush every character, but the watchdog does not call it.

So a real process stop does not run the queue, and it must not: draining hundreds of 160 ms saves would hang exit, and there is no hook that runs while that is still safe. Characters still in a zone are not given `logout()`’s flush. The persist sweep (`map_engine.cpp` 398, every 5 s, `kPersistSweepInterval`) may already have written dirty position, effects, equip, look, and char vars for anyone not `Disappear` or `Shutdown`. Anything newer than that sweep, and the logout-only writes (`SaveLastLogout` and the rest), is not written if the process dies with bots still queued or still in a zone. Queued logouts are skipped, not saved.

## Test plan (M1RV)

1. Put `LOGOUT_PER_TICK = 2` and `LOGOUT_BUDGET_MS = 50` in the server’s `settings/bots.lua`. Confirm `main.DISABLE_INACTIVITY_WATCHDOG` is false and `INACTIVITY_WATCHDOG_PERIOD` is 2000, and that this map is not started as a test server that skips the watchdog.
2. Log in one real character. Let at least 300 bots come online. Confirm the map is still up and the usual once-a-minute tick line is printing.
3. Log that character off. Wait out `LOGOUT_GRACE` (180 s) plus the 5 s presence check.
4. Expect one line `bots: logging out <n> bots, paced` with n at the number still online (cutscenes and a zone-in already in flight wait). Then `bots: <name> logged out (<remaining> online)` a few times a second, not hundreds with the same timestamp. The map must stay up. The watchdog must not log `INACTIVITY WATCHDOG HAS TRIGGERED`.
5. When the queue is done, expect `bots: logged out <n> bots, paced, in <seconds> s`. No bot from this process should still be in a zone. `accounts_sessions` should have no rows for those char ids.
6. Log the character back in during the drain. The empty-server queue should stop, bots still online should stay, and the map should still be up. A later full idle (grace again) should finish the rest.
7. With players online, `!rotatebots` with no count should print the rotate list at once and the logout lines over the following ticks, with the same two drain lines when more than one bot was queued. The map must stay up. Those names should not log straight back in (15-minute park). A bot who gets into a party before their save should stay.

## Assumptions

- Did not compile, and did not run the 300-bot case. Did not read M1RV’s live `settings/main.lua` or the process args, so it is possible that box overrides the 2000 ms default. The kill still means some period elapsed with the main thread stuck.
- Did not measure the 160 ms. It is the crash report. The budget assumes one logout is allowed to exceed 50 ms and the next one does not start.
- `CZoneEntities::ZoneServer` (`zone_entities.cpp` 2138–2207) still calls `removeCharFromZone` (another `persist::flush`) for every character with `requestedZoneChange` or `status == Shutdown` in one pass, and yields only every 16 (2203). Sixteen times ~160 ms is over 2000 ms before that yield. `travel` sets `requestedZoneChange` (`bot_ai.cpp` 4162). Nothing in the bot tick zones the whole population when the last player leaves, so this is not the empty-server path. It is still a main-thread save storm if hundreds of bots zone on the same zone tick. Not paced: that code is in the server tree, which this job does not edit, and holding `travel` back would change when bots zone.
- The pending-zone loop can still call `handoff` (820) for every bot whose destination is another map. `handoff` calls `removeCharFromZone` (a full flush) inline. Same residual, same reason. A failed `enterZone` is queued; a successful one still runs `LoadChar` for every pending bot in that tick. A wave of zone-ins can still stall the main thread. Not paced, because that is a login, and the job says not to change when bots log in.
- `persistSweep` on a worker is the only periodic full-ish save of bots who are not logging out. It skips `Disappear` and `Shutdown`. Not confirmed against a live database.
- Party size, citizen count, and whether anyone is in a cutscene will make the first “logging out N” line smaller than the number who were online at the grace. They are queued on a later tick when the cutscene or the zone-in ends. If the first queue already finished, a later batch of more than one prints the drain lines again.
