# Job SB3 notes

Could not compile here. New calls are functions this module already uses (`settings::get`, `settings::settingsMap`, `settingOr`, `db::preparedStmt`, `splitMode`, `zoneLocal`, `mapPort`, `botCohort`, `cohortOnlineCap`). Nothing outside this folder was edited. `settings/bots.lua` was not touched.

## What changed

**Pool cap** (`localOnlineCap`, `bot_pool.cpp` 1028-1051). `writtenMapCap` (948-965) reads `bots.MAP_CAP_<zoneport>` when this process is split and that key is present, and `bots.MAP_CAP` otherwise. One map ignores the port key. The port is this process's zone port, or `network.MAP_PORT` when the zones do not share one (`692` is the same fallback the startup line already prints). A value above 0 is the ceiling `localOnlineCap` returns. A 0, including a port key that is present and set to 0, leaves the old rule: `MAX_ONLINE` on one map (`1038-1042`), or the zone-count share when split (`1044-1049`).

Startup still prints that number (`bot_module.cpp` 977). `balance` still stops at it (`3216`).

**Cohorts sit outside that ceiling**, the same way they sit outside `MAX_ONLINE`. `sideTarget_[0]` is the pool cap (`bot_module.cpp` 1256). Sides 1-4 are Keystone, Yamato, Famiglia, and the Harem (`1257-1259`). Citizens are side 0, so they count toward the cap. A cohort member counts on their cohort side even if their char id is also in the citizen set. BST cards stay side 0.

**One copy of each ONLINE count** (`cohortGoal`, `bot_module.cpp` 1232-1255). On one map `splitMode()` is false and the target is `KEY_BOTS_ONLINE` / `JP_BOTS_ONLINE` / `WINDY_BOTS_ONLINE` / `HAREM_ONLINE`, capped by the roster, as before (`1239-1241`).

When split, `cohortServedHere` (`bots.h` 2197-2214) is true for the process whose zones include that cohort's meeting zone (`bots.h` 2121). If no running process has that zone, it is true on the lowest live port that serves any other zone of the city:

| Cohort | `key_bot` | Default home | Meeting zone |
| --- | --- | --- | --- |
| Keystone | 1 | `KEY_HOME` bastok | Bastok Markets 235 |
| Yamato | 2 | `JP_HOME` sandoria | Southern San d'Oria 230 |
| Famiglia | 3 | `WINDY_HOME` windurst | Windurst Woods 241 |
| Vanadiel's Harem | 4 | `HAREM_HOME` jeuno | Lower Jeuno 245 |

`HOME` still renames the city. An unknown name, including a trailing space, is replaced with the default city and logged once (`warnUnknownHome`). The other process's target for that cohort is however many of them are already on it (`1243-1245`), so a handoff stays and a second copy is not recruited. `loginNext` skips a side that is already at its target (`2015-2017`).

The host's target is the ONLINE count minus sessions of that `key_bot` on other maps that are still running (`1247-1254`). `cohortSessionCount` (`bot_pool.cpp` 972-1026) counts those with `server_port <>` this port, and only when that port's row in `bot_map_beat` is under 30 seconds old. Loading bots on this map are not in that count, so they are not treated as already somewhere else. One query covers every cohort and is cached for three seconds, the handoff interval. A handoff keeps its session (Job W2) on the destination port, so the host does not log a replacement while they are in transit or on the other map. A failed count keeps the last good number. Until one has succeeded, the host keeps its previous target (0 at startup) instead of the full ONLINE cap. A port that used to beat and then stopped has its cohort sessions and claims released on that refresh, so the slots can be filled again. Yamato and Famiglia have no spare roster, so those same characters have to come back. Other processes still do not recruit.

Each split process stamps `bot_map_beat` from `OnTimeServerTick` (`bot_module.cpp` 989-996), which runs with no player on that map, and once from `prepareSplit`. The bot tick itself does not start until a player zones in.

Placement is unchanged. `cohortLoginPlace` (`bot_world.cpp` 930-952) stands them in the meeting zone, or another loaded zone of that city on the same process. A process that does not run the city releases the claim (`bot_module.cpp` 1805-1812`).

**Pool bots** still log in only where this process can place them: a local camp, or the pool home when that zone is local (`1838-1858`). A home on the other map with no local camp is left for that map. Each process fills up to its own cap from those zones. The zone-count share is what `MAP_CAP` replaces. The placement rule is the spread.

**Citizens** stay on the process that runs their home. `CITIZEN_ZONE` is the home, and the highest `CITIZEN_JEUNO` of those ids live in Lower Jeuno 245 (`bot_citizen.cpp` 777-799). `loginNext` skips one whose home is not local (`bot_module.cpp` 2037). They log in ahead of other pool bots and count toward the cap.

**Hourly line** (`noteMapCensus`, `bot_module.cpp` 3118-3151), called from the tick at `1368`. It runs when split is on, or when the written cap is above 0 (`mapCensusOn`, `bot_pool.cpp` 967-970). The first line is the first tick after a real player zones in (that is when the scheduler starts). The next is an hour later.

```
bots: map <port> cap <n>: <online> online (<pool> pool, <cohort> cohort, <citizens> citizens)
```

`<n>` is `localOnlineCap`. `<online>` is pool + cohort + citizens. Pool + citizens is what the cap limits. Cohort is everyone whose `botCohort` is 1-4, so a city process's online count sits above the cap by that city's group.

## Settings

`settings/bots.lua.example` 13-21 and 226-248. LSB stores one level of the table (`bots.MAP_CAP`, `bots.MAP_CAP_54230`). A nested table is not read. Two `xi_map` processes started from the same directory share one `settings/bots.lua`, so the port key is how they differ. A process started from another directory reads that directory's `./settings/` and can use `MAP_CAP` alone. `XI_BOTS_MAP_CAP_54230` overrides that key only when `MAP_CAP_54230` is already in bots.lua. LSB applies an env var while it walks keys that exist in the Lua table (`settings.cpp`). A missing key is ignored. `MAP_CAP_54230 = 0` is enough for the variable to take effect. The example leaves the port keys unset on purpose.

An explicit `MAP_CAP_54230 = 0` wins over a non-zero `MAP_CAP` and means today's rule on that process. A non-zero `MAP_CAP` with no port key is the ceiling on every process.

## One map, MAP_CAP at 0

`split_` is false and `writtenMapCap` is 0, so `localOnlineCap` returns `MAX_ONLINE` (`1038-1042`). A `MAP_CAP_<port>` key is not read. `cohortGoal` returns the old ONLINE targets (`1239-1241`) and does not query sessions. `noteMapCensus` returns before the clock (`3120-3122`). Logins, the zone share, and the ten-minute cohort line are the previous code. A non-zero `MAP_CAP` on one map does replace `MAX_ONLINE` for the pool. Leave it at 0 on Freetail.

## Test on one machine, two maps

Two `xi_map` processes, distinct `zoneport`s (Job W: the same port on two IPs is one port to this module). Put each cohort's meeting zone on the process that should run it, and keep the rest of that city with it. Example: Bastok 234-237 on 54230, San d'Oria 230-233 on 54231, Windurst Woods 241 with whichever of those should run Famiglia, Lower Jeuno 245 with the Harem's process. One real player, so the tick starts. Edit the server's `settings/bots.lua`, not this tree.

```
MAP_CAP = 0
MAP_CAP_54230 = 30
MAP_CAP_54231 = 15
```

Turn on the cohort switches you want to watch. Defaults already send Keystone to Bastok, Yamato to San d'Oria, Famiglia to Windurst, and the Harem to Jeuno.

1. One map. Stop the second process. Set `MAP_CAP` and any `MAP_CAP_<port>` to 0. There is no `split mode` line and no `bots: map <port> cap` line. Startup says `up to <MAX_ONLINE> online`. Keystone still reaches 25 and Yamato 18 on that process. A zone change does not log `handed to map`.

2. Both processes. Each logs `bots: map <port> serves <n> zones` and `bots: split mode: 2`. Startup says `up to 30 online` on 54230 and `up to 15 online` on 54231.

3. Within a few seconds of the player zoning in, each process logs `bots: map <port> cap <n>: <online> online (<pool> pool, <cohort> cohort, <citizens> citizens)`. The three counts add up to online. Cap is 30 and 15. The same line an hour later is the steady snapshot. The first line can still be mid-login.

4. Cohort share. After logins settle:

```sql
SELECT b.key_bot, s.server_port, COUNT(*) AS n
FROM bot_pool b
JOIN accounts_sessions s ON s.charid = b.charid
WHERE b.enabled = 1 AND b.key_bot BETWEEN 1 AND 4
GROUP BY b.key_bot, s.server_port;
```

`key_bot` 1 is only on the process that has Bastok Markets, and `n` is at most `KEY_BOTS_ONLINE` (25). `key_bot` 2 is only on Southern San d'Oria's process, at most 18. Famiglia and the Harem follow their meeting zones the same way. A process that does not have the meeting zone stays at 0 on the ten-minute `key bots` / `jp bots` / `famiglia bots` / `harem bots` line, unless a handoff has arrived. `SELECT charid, COUNT(*) FROM accounts_sessions s JOIN bot_pool b ON b.charid = s.charid GROUP BY charid HAVING COUNT(*) > 1` is empty.

5. Pool and citizens. On each process, pool + citizens in the hourly line stays at or under that process's cap. A citizen whose `CITIZEN_ZONE` (or Lower Jeuno, for the `CITIZEN_JEUNO` ids) is on 54230 does not appear on 54231. A pool bot is placed in a camp or home that process runs.

6. Cap off again. Set the port keys to 0 (or remove them) and `MAP_CAP` to 0. Restart. Startup `up to` is the zone share `(MAX_ONLINE * localZones + allZones / 2) / allZones`. The cohort share in step 4 still holds. That part follows split mode, not the cap.

## Risks

- The cap does not include cohort bots. A city process's tick is the pool cap plus that city's ONLINE count. Size the cap so the sum stays under the A5 bar (worst module tick under 800 ms). This tree did not remeasure that.
- `MAP_CAP = 400` with no port keys gives every process a ceiling of 400. Set `MAP_CAP_<zoneport>` per process.
- A non-zero cap on one map replaces `MAX_ONLINE`. Freetail stays at 0 until a split is actually configured.
- A cohort whose meeting zone is on a map that is not running is recruited by the lowest live port that serves any other zone of that city, and that process logs a warning. If no running process serves any zone of the city, the cohort does not log in, and the log says so once. A process that is up but has not loaded the meeting zone still owns recruitment: logins wait, they are not moved. Splitting one city across processes leaves recruitment on the meeting-zone process while that process is up.
- A handoff keeps the same bot and still counts toward the share, so the home process does not fill another slot. The traveller stays on the destination. A free bot over the share on the home process can be logged out. A party member is not free, so a party can sit above the share until someone is free. When the session ends, the home process fills back up at the meeting zone.
- The session count is one main-thread query for every cohort, about every three seconds, plus a release of cohort rows on ports whose beat is older than 30 seconds. The beat itself is one write every few seconds on the time-server tick, not on the bot tick. A failed count keeps the last good number. Until the first success the host does not fill the cohort. `LOGIN_INTERVAL` below three seconds can admit one extra before the cache refreshes. A crashed map's cohort sessions are released after the beat goes stale, not when that port restarts. Pool-bot sessions on that port still wait for `clearStaleState`. A port that has never written a beat is not released (it may still be starting) and its sessions are not counted.
- Two processes that share a `zoneport` and differ only by IP are one port here (Job W). Their port keys would be the same key.

## Review fixes

- Host over-share (`bot_module.cpp` cohort goal): fixed. The host counts other maps with `server_port <> mapPort()` joined to a live beat, instead of subtracting local `online_` (which includes bots still loading) from every session.
- Dead map holds the share (`bot_pool.cpp` cohort session count): fixed. Each split process stamps `bot_map_beat` while it is up. Sessions on a port that has not stamped for 30 seconds are not counted, and that port's cohort sessions and claims are released so the home map can log those characters in again.
- Cohort logs in nowhere (`bots.h` `cohortServedHere`): fixed when the meeting zone's process is down. The lowest live port that serves any zone of the city recruits, and logs a warning. A bad `*_HOME` such as `Bastok ` is not a zero-online bug: `cohortHomeName` already substitutes the default city, so `cohortCity` is not null. A one-time warning now names the ignored setting. `warnNoCohortCity` covers a cohort that really has no city.
- Port cap on one map (`bot_pool.cpp` `writtenMapCap`): fixed. `MAP_CAP_<port>` is read only when `split_` is true. One map uses `MAP_CAP` only.
- Failed session count (`bot_module.cpp` cohort goal): fixed. A failed count keeps the last good number. Until a count has succeeded, the host keeps its previous target instead of the full ONLINE cap.
- Role mix uses the full cap (`bot_module.cpp` `loginGroup`): fixed. `keyQuota` is sized from `sideTarget_[cohort]`, this process's share.
- Env var note (this file): fixed. `XI_BOTS_MAP_CAP_<port>` applies only when that key is already in bots.lua. A missing key is ignored, including the unset keys in the example. `0` is enough for the variable to override it.
- Idle session queries (`bot_pool.cpp` cohort session count): fixed. One query covers every cohort and refreshes on the 3 second handoff interval. It is not one query a second per cohort while the cohort is full.
