# JOB WD notes

sync10 died at 06:09:40 on one main-thread tick. The line before the watchdog was `Vana'diel day tick... (current tick: 1385)` (`time_server.cpp:148`), then `Player playtime saving finished` (`zoneutils.cpp:510`). The two churn loops in that same minute are separate: they spam the log, and they are not what held the tick for 2 seconds.

`settings/bots.lua` was not changed.

## Loop A: job quest and the nation walk

Item 940 is the Paladin squire root (`bot_job_data.h:93`). Dipudapu is Famiglia key bot 3, so this is the job-unlock runner, not a pool stagger.

### Cause

`jobUnlock` treated the hour backoff as expired whenever any trip was set (`bot_mission.cpp:5793`, previously `if (!bot.mission && tick < bot.jobNext)`). The order on one tick was:

1. The quest needed an item, paused a plain nation walk, and dropped it (`bot_mission.cpp:6008`).
2. `seekPlayerItem` returned no source, logged `job quest stopped: no source for item`, set `jobNext` an hour ahead, and dropped the trip (`bot_mission.cpp:6061`).
3. `onMission` saw an empty slot and logged `mission trip started (owns movement)`.

The next tick had a nation trip again, so the hour check was skipped and the same three lines repeated. 87 times in about 45 seconds.

`hasSource` (`bot_ai.cpp:9057`) is the dry check: a shop, a craft that is ready or whose mats are elsewhere, a gather, a fish, or a loaded drop.

### Fix

The wait now matches the subjob quest. Only an open job trip continues; a nation trip started after the stop does not clear it (`bot_mission.cpp:5793`).

Before the pause, a missing item with no player source sets the hour and returns. A nation trip is left in place. An open job trip is the only one dropped (`bot_mission.cpp:5994`). `itemHasPlayerSource` (`bots.h`, `bot_ai.cpp:9079`) is that check.

A craft whose materials are somewhere else still looks like a source, so the old pause can run once. The hour then holds, including while the mission walk is set.

### Same pattern elsewhere

Subjob already had the right wait (`bot_mission.cpp:6643`). `armSubjob` still replaced the trip before the hunt noticed there was no drop (`bot_mission.cpp:6549`). The check at `bot_mission.cpp:6696` now sets the hour and returns without arming, when the item is missing, this bot does not already own a subjob trip, and neither `itemHasPlayerSource` nor `farmSpotPrefer` can produce it.

Limit breaks already hour-blocked before the nation drop (`bot_mission.cpp:7402`). The drop itself ran first (`bot_mission.cpp:7475`), and later returns (quest status, a member on LB2) set no block, so the mission runner filled the empty slot. That drop is gone. `armLimit` (`bot_mission.cpp:6948`) drops a non-break trip only when the break walks or holds the camp. `needPiece` (`bot_mission.cpp:7183`) drops a nation trip only after a shop or a farm has started. No source calls `noteLimitBlock`, which drops a break trip only (`bot_mission.cpp:6837`). A later result keeps the nation walk, and the short `missionNext` gap at `bot_mission.cpp:7407` applies.

Expansion jobs and the beastmaster card are the same `jobUnlock` path (`bot_mission.cpp:5813`, `bot_mission.cpp:5852`). Their hour backs already dropped only a job trip. They now share the gate at `bot_mission.cpp:5793`.

Pool missions do not take the slot back while a job, subjob, or limit-break trip owns it (`bot_mission.cpp:7979`). `missionNext` applies when there is no trip (`bot_mission.cpp:8077`). A pool errand is that trip, so nothing was changed there.

## Loop B: the same shield every half second

### Cause

`wearOwned` (`bot_gear.cpp:1582`) sends `GP_CLI_COMMAND_EQUIP_SET` for the best owned piece in each slot. Success was "the equipped pointer changed". `EquipArmor` clears the slot before it decides the piece can stay. A refused shield changes the pointer because it came off, and the log still said `equips Clipeus`.

The plan leaves the sub slot empty for a two-handed weapon or an empty main hand. `wearOwned` does not. It still picks a shield (`fits` only requires `IsShield`). The pass does main, then sub. The two-handed weapon strips the shield. The shield then strips the weapon, or the server refuses the shield after clearing sub. The next pass, about half a second later, does it again. Clipeus, Mandraguard, and Metal Slime Shield are that loop. The owned-gear cache and the charm-staff hold are not: the hold already skips this pass (`bot_gear.cpp:1591`), and the cache does not decide whether the equip landed.

### Fix

A piece already in the slot, by item id, is not sent again (`bot_gear.cpp:1737`).

A shield is not sent while the main hand is two-handed or hand-to-hand. One line: `leaves Clipeus off (two-handed weapon)` or `hand-to-hand` (`bot_gear.cpp:1745`).

After a send, the slot has to contain that item id. Otherwise one line, `leaves <name> off (job)`, `(slot)`, or `(refused)` (`bot_gear.cpp:1769`). The id is stored on `Bot::wearNoted` (`bots.h:1762`) and skipped until the main job or the main-hand item changes (`bot_gear.cpp:1608`). A weapon change inside the same pass updates that main-hand id, so the shield is not retried on the next tick for the weapon just put on.

## Day rollover

### Cause

`time_server` reaches a new Vana'diel hour every 2400 ms (`time_server.cpp:119`). Hour 0 is the day (`time_server.cpp:143`). That block is the only work the earlier hours did not do:

- `OnGameDay` per zone, then weekday latents per character (`time_server.cpp:150`).
- `zoneutils::SavePlayTime` (`time_server.cpp:161`), one `UPDATE chars` per character in every zone (`zone_entities.cpp:1431`, `charutils.cpp:6292`). The finished line is printed after that loop (`zoneutils.cpp:510`).

About 580 bot characters made that one unyielding database pass. Other Vana hours in the same 56 minutes, including `onGameHour`'s mob walk, did not trip the watchdog. The "about 60 mobs" breadcrumb is the zone pass the watchdog snapshot caught, not a bot log.

Nothing in the bot module runs inside that task. `OnTimeServerTick` is after the save (`time_server.cpp:193`), and this module does not override it. Checked and left alone, because they run on the 400 ms bot tick that was already about 200 ms:

- Harem windows are one NM at a time (`bot_harem.cpp:110`). `noteDeaths` (`bot_harem.cpp:844`) is every bot tick (`bot_harem.cpp:1236`), not the day change.
- Ship departures are one modulo, and a zero interval is guarded (`bot_route.cpp:1979`).
- The Mhaura ferry waits for Vanadiel hour `% 8 == 4` inside an open event (`bot_mission.cpp:2723`). It is not a scan.
- Citizen trips do not schedule on Vanadiel time.
- The vendor cache key is the Vana hour and weekday (`bot_shop.cpp:1209`). The next shop call rebuilds it. Bots are not all rescanned on the day tick.

### Fix

Two parts. The mass write is not in this worktree.

`CZoneEntities::SavePlayTime` skips a session whose IP is 0 (`zone_entities.cpp:1441`). Bot sessions are `IPP(0, charId)` (`bot_module.cpp:3198`). Real clients have a non-zero IP. `GetPlayTime()` defaults to folding the elapsed time into memory (`char_entity.cpp:993`), so skipping the row does not freeze the counter. Logout still writes it (`charutils.cpp:7700`).

This file is `server-grokbuild/src/map/zone_entities.cpp`, outside the bot worktree. The day tick still writes every bot if that file is not in the build.

The worktree side writes one online bot per 400 ms logic tick (`bot_module.cpp:1385`, cursor `playAt_` at `bot_module.cpp:4259`). A few hundred bots finish a pass in a few minutes. That write is on the bot tick, not inside the day task. The new-adventurer flag inside `SavePlayTime` still runs on that bot's turn.

## What to watch at the next rollover

The gap from `Vana'diel day tick` to `Player playtime saving finished` should be the real players only, and that whole tick should stay under 2 seconds. `OnGameDay` and the weekday latent pass still run there. If the gap is still huge, `zone_entities.cpp` was not in the binary and the mass `UPDATE` is still on the day tick. The one-bot save in `bot_module.cpp` does not remove it.

Loop A: one `job quest stopped: no source for item 940`, then nothing from that quest for an hour, and the mission walk is not started again on the next tick. The same for a subjob `no source` line. A limit break that is not walking yet should not log `mission trip started` on every tick.

Loop B: one `leaves Clipeus off (two-handed weapon)` (or `hand-to-hand`, `job`, `slot`, `refused`) per bot and weapon. Not `equips Clipeus` every half second. A job change or a new main-hand weapon may try the shield once more.

## Part 2: prepare every tick

At 579 bots the minute line had prepare at 100–150 ms inside upkeep. That is the shield loop asking for a full `prepare` on every tick, not a level that never stuck.

### Cause

`holdForWeapon` (`bot_gear.cpp:2742`) and `shopWeaponInTown` (`bot_gear.cpp:2664`) set `regear` whenever a main-hand weapon was in a bag and the slot was not ready. The upkeep block then ran `prepare` and cleared the flag (`bot_module.cpp:1651`). The next think set it again.

The plan can name a shield the bot owns while the weapon that will actually be worn is two-handed: the plan's sword is not in the bag, and a great axe is. `prepare` equipped the axe, then the shield, and the shield took the axe off (`bot_gear.cpp:1967` now stops that). `wearOwned` did the same swap, which is loop B. The bot was unarmed at the end of the tick, so the next tick prepared again. A handful of those prepares is the whole 100 ms.

`preparedLevel` is not the loop. `prepare` writes it at the start (`bot_gear.cpp:1839`) and again at the end (`bot_gear.cpp:2044`), after the script. What did drop a prepare was clearing `regear` while the bot was still engaged, before `prepare` ran. A job change that did not change the level was forgotten for the rest of the fight.

### Every ask

`askRegear` (`bots.h:1849`) sets the flag once per reason and key. The same pair does not ask again.

- `job` (`bot_gear.cpp:1155`), once per job change. The key is the new main job.
- `weapon` (`bot_gear.cpp:2664`, `bot_gear.cpp:2742`). This is the loop. The key is the owned weapon. It stays until that weapon is actually in the main hand (`clearWeaponRegear`, `bots.h:1861`).
- `ammo` and `skip` (`bot_ai.cpp:9235`, `bot_ai.cpp:9238`, `bot_ai.cpp:9975`). A new skipped id, or the switch to a ranged weapon with no ammunition. `rememberSkip` and `bareRanged` already made these one-shot. The ask uses the same edge.
- `shop` (`bot_shop.cpp:732`), once per equipment purchase.
- `auction` (`bot_auction.cpp:1405`, `bot_auction.cpp:1535`, `bot_auction.cpp:1556`, `bot_auction.cpp:1696`), once per miss, buy, or late grant.

Checked and left alone, because they do not set `regear`:

- `noteBareWeapon` only logs. A weapon already in the bag returns before the line.
- TK2's owned-gear cache answers a slot for a few seconds. It does not ask for `prepare`.
- BS3's charm staff sets `bstCharmHold` and, when the staff should come off, `wearCheck`. That is `wearOwned`, not `prepare`.
- LF, pool errands (PE), and the small purse (SP) do not ask. A purse purchase goes through the shop ask above.
- NM scrolls go through the `skip` and `ammo` asks. `readScroll` does not set the flag.
- Leaving a fight or a party sets `wearCheck` only.

`regear` is cleared only after `prepare` ran (`bot_module.cpp:1651`). A fight keeps the ask, and the first calm tick prepares once. The weapon key is the exception: it is kept until the main hand is ready, so a shield that still wins does not schedule another `prepare`.

A hand-to-hand weapon now drops the shield in the plan as well (`bot_gear.cpp:283`, `bot_gear.cpp:364`). Monk already did. Puppetmaster did not.

### The minute line

Once a minute, with the tick line, including when tick profiling is off:

`bots: prepare: <n> runs (<m> regear, <k> level), <reason> <count>, ...`

`n` is prepares. A run that was both a level change and an ask counts as regear, so `m + k` is `n`. The three reasons are the busiest asks, or `level` when the level moved and nothing had asked. A quiet minute is `0 runs (0 regear, 0 level)`.

### Gear and wear

`wearOwned` was a Gear span inside the Wear span, so the minute line showed the same time twice (`gear` equal to `wear`). It is a Wear span now (`bot_gear.cpp:1587`). A span inside another of the same part is counted once. A purchase that calls `wearOwned` on its own is Wear, not Gear.

Upkeep still includes review, prepare, wear, starter, sort, restock, and linkshell. Those pieces are also listed on their own. Gear is a vendor or bag scan only.

### What to watch

`prepare` on the profile line should fall to the bots who actually changed level or job, bought a piece, or found a weapon in the bag. Not 100 ms every tick. The new line should be a small `n`, and `weapon` should not be thousands.

One `leaves Clipeus off` per bot and weapon, then the weapon stays on. Not `equips Clipeus` every half second, and not a prepare on the tick after it. A job change during a fight prepares once the fight ends, even when the level did not change.

## Review fixes

- `bot_mission.cpp` needPiece: fixed. A fetch that starts no longer calls `dropTrip`. The nation slot is cleared without `dropFocus`, so `farmItem` and `farmGoal` stay, and the nation route is ended only when the fetch did not replace it. A later or a no-source still leaves the trip.
- `bot_gear.cpp` wearOwned: fixed. A main-hand change inside the pass clears the wear notes, then puts back a refusal of the weapon just sent, so the shield is tried with the new weapon in the sub pass.
- `bots.h` askRegear: fixed. A weapon ask keeps the job, shop, or auction reason it replaced. `clearWeaponRegear` restores that reason and leaves `regear` set, so the prepare still runs and the minute line names it. A weapon-only ask still clears.
- `bot_gear.cpp` holdForWeapon: fixed. An owned weapon that is not in the hand keeps holding (`return true`), so Solo is not started and stopped for "no weapon" and a bot invite is not declined. The ask waits on `weaponTryAt` (one minute) and the same weapon is not prepared again.
- `bot_mission.cpp` needPiece busy path: fixed. A nation trip that comes back while the shop or farm is still running is ended there, without `dropFocus`.
- `bot_gear.cpp` wearOwned: fixed. Noted ids are left out of the pick, so the next piece in the bag is tried. A miss is remembered for five minutes, not until the job changes, and a job or main-hand change still clears the list.
- `bot_mission.cpp` jobUnlock: fixed. A job trip that is mid-zone returns before the no-source drop, the same way the cohort party already did.
- `bot_mission.cpp` jobUnlock: fixed. The dry source scan is skipped while a job trip is open. `seekPlayerItem` does that scan once.
- `bot_module.cpp` prepare line: fixed. A reason past the eight named rows counts as `other` and can appear in the top three.
- `bot_gear.cpp` / `bot_module.cpp`: fixed. Upkeep calls `clearWeaponRegear` when the main hand is ready, including a party bot and a bot outside town, so the same weapon can ask again after it comes off.
