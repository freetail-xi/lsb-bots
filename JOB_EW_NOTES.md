# Job EW notes

`bots.ENDGAME_WAKE` defaults to false (`settings/bots.lua.example:171`). `FRESH_START` forces it on (`bots.h:579-582`, `settings/bots.lua.example:24-26`). While it is off, every duty below behaves as its own switch already did, and `flagKeyBots` still fills. `settings/bots.lua` was not edited. This tree was not compiled.

Sky, Sea, Dynamis, the hourglass, and a cohort alliance use level 75 (`kEndgameLevel`, `bots.h:572`). That is the hourglass errand's own floor (`bot_hourglass.cpp:54`, `kLevel`) and the level the test sets six Keystone to. `main.DYNA_LEVEL_MIN` (default 65) is still the Trail Markings menu check; the cohort gate is 75, so six at 65 do not wake Dynamis. A Harem HNM or king uses the lowest party average `fitsLevel` already accepts (`bot_harem.cpp:536-545`). Field lotteries (`kind` 0) are not duties.

The count is enabled `bot_pool` rows of that `key_bot`, from `char_stats.mlvl`, or from the loaded `GetMLevel()` when this process has the character (`bot_eg.cpp:1405-1414`). `char_jobs`, `bot_pool.level`, and `card_level` are not read. A member counts at a level when that number is at least the duty's level. The result is cached for 60 seconds (`bot_eg.cpp:1357`). A failed read keeps the previous levels and still waits 60 seconds (`bot_eg.cpp:1418-1423`). Entering still uses the loaded main level, so a SQL write does not pull a body that is still level 1 until that character logs in at the new level.

`n` in the asleep line is how many members have reached that level. Each line is logged once per change, not every tick (`bot_eg.cpp:1456-1476`). `wakes` is logged only when that duty was already asleep. The first ready call sets woke and prints nothing.

```
bots: keystone dynamis asleep (0/6 at 75)
bots: keystone dynamis wakes
bots: keystone hourglass asleep (2/6 at 75)
bots: keystone hourglass wakes
bots: yamato sky asleep (0/6 at 75)
bots: yamato sky wakes
bots: famiglia sea asleep (5/6 at 75)
bots: famiglia sea wakes
bots: keystone alliance asleep (1/6 at 75)
bots: keystone alliance wakes
bots: harem fafnir asleep (0/6 at 75)
bots: harem fafnir wakes
bots: harem adamantoise asleep (3/6 at 65)
bots: harem aiatar asleep (0/6 at 46)
```

Cohort words are `keystone`, `yamato`, `famiglia`, and `harem` (`bots.h:1833-1844`). Harem duty words are the NM name, lower case (`bot_harem.cpp:548-550`). Fafnir's floor is 75. Adamantoise's is 65. Aiatar's is 46.

## What changed

`settings/bots.lua.example:166-171` adds `ENDGAME_WAKE = false`. `bots.h:571-582` is `kEndgameLevel`, `kEndgameNeed`, and `endgameWakeOn`.

`bot_eg.cpp:1354-1519` is the cache, the count, and the two log lines. `endgameWakeTick` (`1480-1519`) runs once a minute, and on the first tick, for each cohort whose switch is on. It checks `sky`, `sea`, `dynamis`, `hourglass`, and `alliance` only while that duty's own switch is on. Harem is not in this tick. `bot_module.cpp:995` calls it before `keyAllianceTick`.

`bot_pool.cpp:1071-1078`. `flagKeyBots` returns before any `UPDATE` only while `FRESH_START` is on. That reset's SQL rows are the cohort, and every live level is 1, so the fill would flag pool bots. Flags already stored stay. `ENDGAME_WAKE` alone does not skip the fill. The fill is the old one, highest level first, and it still requires `key_bot = 0` (`bot_pool.cpp:1186`). `flagHarem` (`bot_pool.cpp:1200`) still flags women at 20 or more who reach Jeuno, including after a fresh start.

`bot_hourglass.cpp:773-789`. An endgame bot does not start or keep an hourglass errand until six of that cohort are at 75 and this body is at 75. A zone change already in flight (`Disappear` or `requestedZoneChange`) is not released on that tick. Missions, camps, and parties are not this function.

`bot_ai.cpp:5876-5895` in `refuseEvent`. A cohort member is not zoned into Sky, Sea, or Dynamis while that duty is asleep, or while this body is under 75. A bot with no cohort is unchanged. The switch still has to be on: `eventZoneOn` is false when `SKY`, `SEA`, or `DYNAMIS` is off, and this block does not run.

`bot_ai.cpp:6144-6155` in `approachDynamis`. Same rule for the Trail Markings walk. A member under 75 does not walk them.

`bot_keyalliance.cpp:136-140`. A member under 75 does not hold the entry item, and a party with any member under 75 is not the holder (`partyAtEndgame`, `bot_keyalliance.cpp:208`). `467-470` does not form from that holder party. `518-521` does not invite a party with a member under 75. `581-584` does not form the alliance while fewer than six are at 75. `endRuns` still runs, so an alliance already up can still break. Ordinary parties are `formParties`, which this file does not call.

`bot_harem.cpp:554-575`. Once a minute, each `kind` 1 and `kind` 2 NM logs asleep or wakes for cohort 4. Called from `haremTick` at `924`, which still returns immediately when `HAREM_NM` is off. `828-834` in `pickIndex` skips an HNM or king the leader is not high enough for, or that the cohort is not ready for, and keeps looking at field NMs. `1194-1214` drops a hunt that is no longer allowed only before `hunt.going`. Once the walk has started, a delevel or a short cohort does not release it. `1250-1253` does not invite another party whose leader is under that hunt's floor. `bot_ai.cpp:8016-8030` does not `travel` a Harem member into a zone where that member's party or alliance leader is walking an HNM or king, or on that leader's `harem` trip, when the member is under the floor. A follow travels toward that leader, so the same gate covers it. Another party's hunt does not block a camp. `haremHuntGate` is `bot_harem.cpp:1311-1363`.

## How to test alone

Switch off. `ENDGAME_WAKE` false and `FRESH_START` false. Turn `DYNAMIS` on the way it already had to be (`ALLIANCE` as well, because `dynamisOn` requires both). There is no `asleep` line and no `wakes` line. A Keystone bot who already met the old hourglass and Trail Markings checks still does. With `KEY_BOTS` on and fewer than `KEY_BOTS_POOL` rows flagged, the old `bots: key bot <name>` fill lines still appear.

Switch on, everyone level 1. `ENDGAME_WAKE` true, or `FRESH_START` true. `ALLIANCE`, `KEY_BOTS`, `DYNAMIS`, and `DYNA_HOURGLASS` true. The 25 Keystone rows stay `key_bot` 1. `char_stats.mlvl` for those 25 is 1. `char_jobs`, `bot_pool.level`, and `card_level` can stay 75. Restart the map and watch from the first tick.

- `bots: keystone dynamis asleep (0/6 at 75)`
- `bots: keystone hourglass asleep (0/6 at 75)`
- No hourglass errand, and no Trail Markings walk.
- No `bots: key bot` line. With the 25 already flagged, the fill is already full. With `FRESH_START` on, the fill does not run even when the cohort is short. `SELECT COUNT(*) FROM bot_pool WHERE key_bot = 1` is still 25. Rows that are 2, 3, or 4 are still 2, 3, or 4. With `ENDGAME_WAKE` on, `FRESH_START` off, and fewer than `KEY_BOTS_POOL` rows already flagged, the old `bots: key bot` fill lines appear.

Six at 75. Pick six of those Keystone charids. Set `char_stats.mlvl` to 75. Do not write `char_jobs`, `bot_pool.level`, or `card_level`. Leave the other 19 at 1. Log those six in so the loaded main level is 75. Within 60 seconds of the cache:

- `bots: keystone dynamis wakes`
- `bots: keystone hourglass wakes`

Those six may walk the Trail Markings and start the hourglass errand, subject to the old checks (hourglass key item, nation rank, `DYNA_LEVEL_MIN`). A Keystone bot whose loaded level is still 1 does not walk the markings and is not zoned into Dynamis. They still party, do missions, and camp.

Sky, Sea, and the alliance are the same at 75, with `SKY`, `SEA`, or `KEY_ALLIANCE` on. The lines are `sky`, `sea`, and `alliance`.

Harem. `HAREM` and `HAREM_NM` on, wake on, the roster at level 1. The first tick logs one asleep line per HNM and king, including `bots: harem fafnir asleep (0/6 at 75)`. Field NMs still hunt. Set six Harem `key_bot` 4 bodies to 75 the same way and log them in. `bots: harem fafnir wakes`. A Harem member whose loaded level is under 75 is not zoned to that hunt. A lower party camping in the same zone is not stopped by another party's hunt. The other five at 75 may go. A hunt already walking is not dropped when the leader delevels in the fight.

## What could not be confirmed

This worktree cannot compile. The manager compiles it. The SQL was not run against a database, and no map was started, so the log lines were not seen on a live process. `GetMLevel` after a SQL write was not checked; the entry gate uses the loaded character, which is why the six have to log in after the update.

## Review fixes

- `bot_ai.cpp` harem travel gate: fixed. `haremHuntGate` matches a going hunt only when this character's party or alliance leader owns it, or the trip is that leader's `harem` walk. A follow travels toward that leader, so it is the same check. Another party's hunt no longer blocks a camp or a quest.
- `bot_pool.cpp` `flagKeyBots`: fixed. The fill returns early only when `FRESH_START` is on. `ENDGAME_WAKE` alone still fills from `key_bot = 0`, highest level first, so a database with no SQL cohort still gets one.
- `bot_eg.cpp` level count: fixed. The count is `char_stats.mlvl`, or the loaded `GetMLevel()` when this process has the body. `char_jobs` is not read, so a high side job does not wake a duty the main cannot enter.
- `bot_eg.cpp` level cache: fixed. A failed query sets `cache.at` as well and keeps the previous levels, so the join is not repeated every tick.
- `bot_hourglass.cpp` mid-zone release: fixed. While `status` is `Disappear` or a zone change is requested, an errand already in flight is not released. That tick falls through to the old zoning checks.
- `bot_keyalliance.cpp` low members: fixed. `partyAtEndgame` leaves out the holder's party and any invited party that has a PC under 75, so that member is not walked to the entrance.
- `bot_pool.cpp` `flagHarem`: not a bug. The Harem is meant to grow from women who reach Jeuno at 20 or more, fresh start included. `flagHarem` still runs.
- `bot_eg.cpp` startup `wakes` line: fixed. `wakes` is logged only when `state.asleep` was already true. The first ready call sets `woke` and prints nothing.
- `bot_harem.cpp` hunt dropped mid-fight: fixed. The level and cohort check releases a hunt only before `hunt.going`. Once the walk has started, the fight is left alone.
