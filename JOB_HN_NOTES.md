# Job HN notes

`settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## 1. Vanadiel's Harem never hunts

Harem never reached a pick. `haremSteer` only runs for the party leader (`bot_ai.cpp:11933`–`11936`: `haremNmOn()`, `haremBot`, `PParty != nullptr`, `ownMove`, and `GetLeader() == PChar`). The 14 bots were solo in the meeting city, so the steer never ran. `fitsLevel` (`bot_harem.cpp:592`) already accepts a kind-0 row when the party average through average+5 overlaps `lo`..`hi`. Kind 0 at 20–74 fits many rows. The 3-second pick clock (`bot_harem.cpp:1369`–`1393`) deletes a due entry and treats a missing one as due, so it still picks every 3 seconds. `hoursOpen` (`bot_harem.cpp:109`) treats `hourStart == 255` as always open, and a window that wraps past midnight uses `hour >= start || hour < end`. Vanadiel hours are 0–23. None of those were the blackout.

`bots: harem skips kings (item-pop only; era_HNM_System is off)` (`bot_harem.cpp:1195`) is the era probe. `kingDue` stays false while that probe is off, so kind 2 is not picked. Kind 1 still has to be up, or inside 30 minutes of its respawn. Zero "asleep" lines is `ENDGAME_WAKE` off: the wake gate is not consulted, so it never logs.

Two things kept them solo.

`formParties` (`bot_module.cpp`) seeded one cluster per pass, the largest gathering in any zone. Pool leftovers in Selbina and Lower Jeuno stayed larger than the Harem cluster, so side 4 never called `beginRecruit`. A party of one is not a party: `PParty` stays null until someone accepts.

An empty zone (Ddd was not in Jeuno, so `active` is false) hit `standIdle` (`bot_ai.cpp:12074`) and returned. That return sat in front of the home-city walk and in front of the shop walk. A Harem bot outside Lower Jeuno never arrived. With `PLAYER_ITEMS` on, an unarmed bot's invite either declines or sets `bot.shop` (`bot_ai.cpp:11359`, `holdForWeapon` at `bot_gear.cpp:2442`) and then the idle stand ate the walk, so the buy never finished and the next invite declined again.

Fix:

- One new party per cohort side per pass (`bot_module.cpp:1948`–`2092`). The pool still seeds its own best town. Harem (side 4) seeds the largest cluster already in its meeting city (`cohortGathered`, Lower Jeuno when that zone is on this process). A lone bot still waits when an open party on the same side can take them.
- Before the idle stand, three cheap checks (`bot_ai.cpp:12037`–`12068`). A shop already started keeps walking. A solo cohort member who is not in the meeting city travels home (`cohortLoginPlace`, same guards as the old home walk: not a citizen, not on a mission, hourglass, or bag trip, not with a player, not heading out, not farming or sitting, not already recruiting, status normal). An unarmed cohort member standing in that city buys a weapon. `holdForWeapon` already waits a minute after a miss, and this path only runs for an unarmed gathered cohort solo, so the vendor scan is not done for the pool.
- Once a party of two exists, the leader's next steer calls `pickIndex` (`bot_harem.cpp:959`). A loaded zone with a real spot (x or z not 0; `travel` refuses the origin) and no foreign claim is a pick. Kind 0 wins on the first such row. Kind 1 is kept when `longDue` says it is up or due inside 30 minutes. Kind 2 still needs `kingDue`, which stays false while era is off.
- `sightOf` (`bot_harem.cpp:215`, `239`) matches the script name and, when it differs, the packet name. Underscore and case are ignored, and the compare does not allocate a folded copy per mob. A region spawn at 0,0 until it is up is still "no spot".
- A miss logs once per leader per 10 minutes from that same pass (`bot_harem.cpp:1060`, called at `1407`): `bots: harem <leader> no pick (<reason>)`. The reason is the largest pile of level-fitting rows: `level` when none fit, otherwise `no spot`, `zone` (`GetZone` null), `claimed`, `resting`, `held`, `hours`, `asleep` (endgame wake), or `not due` (kind 1 or 2). It is not logged on the 3-second early-out.

Log lines:

- `bots: <name> recruiting (band A-B) in zone Lower Jeuno` — a Harem party has been seeded. Invites follow on the existing invite path.
- `bots: harem <leader> no pick (<reason>)` — the leader has a party and the sweep found nothing. Once per leader per 10 minutes. After a party exists, the absence of this line means a pick landed.
- `bots: harem <leader> asks <player> in on <nm> (<zone>)` — only when a real player in range was told. Ddd at level 1 is not asked. A hunt with nobody to ask starts the walk with no extra line.
- `bots: harem skips kings ...` — still expected while era is off. It is not a hunt.

`no spot` means the zone is loaded and no listed mob has a real position. `zone` means that NM's zone is not on this process. `travel` will not invent a coordinate.

## 2. PB stale party meet

`formParties` runs before the per-bot `reviewJob`. It chose the town from the level they logged in on, then `takeJob` (`reason` `home`) changed RDM14 to DNC50 in the same tick, and `think` walked to Selbina. The next grouping pass, up to 4 seconds later, logged Lower Jeuno.

Fix, with no extra scan on ticks that do not change a job or a level:

- For a pool bot, `formParties` calls `reviewJob` before `partyMeetFor` (`bot_module.cpp:1964`–`1970`). The first `heads to` line is the town for the job they just took. A second `reviewJob` later in the tick returns at `jobRolledTown` (`bot_gear.cpp:2252`).
- `takeJob` calls `retargetPartyMeet` after the job line (`bot_gear.cpp:2175`, `bot_ai.cpp:7499`). A meet already set is pointed at the town for the level they are now. `setPartyMeet` (`bot_ai.cpp:7478`) logs only when the zone changes, so a job change that stays in the same town does not log again.
- A ding that is not a job change does the same (`bot_module.cpp:1154`–`1158`). Under level 10 the meet is cleared.

Romaumont's first line should be `bots: Romaumont heads to Lower Jeuno to form a party (level 50)`, after `changes job RDM14/WAR50 -> DNC50/WAR50 (home)`. A later level-up that crosses 18, 32, 50, or 65 logs a new `heads to` only when the town changes.

## Review fixes

- bot_ai.cpp:7522 retargetPartyMeet — fixed: return before setPartyMeet or clearPartyMeet while a shop, farm, fish, craft, gather, auction, or bazaar trip is on, or a mission, hourglass, or bag trip is on, so endRoute is not called on that walk.
- bot_ai.cpp:12044 home walk — fixed: the hoisted walk runs only in an empty zone, when the bot can change state, when no mob's battle target is the bot, and when `playerFollowParty` is 0. An occupied zone still uses the later copy, after a cast, a rest, a follow, and a fight.
- bot_ai.cpp:12057 home walk bounce — fixed: both home walks skip while `toStarter` is set or the bot is under SOLO_BELOW in a starting area, so a support job is not pulled back to the cohort city.
- bot_ai.cpp:12039 shop walk — fixed: only a cohort bot walks an open shop in an empty zone, and neither that walk nor the weapon buy runs while a mob's battle target is the bot. `holdForWeapon` is not called in that fight.
- bot_module.cpp:1968 formParties — fixed: after reviewJob, a level under SOLO_BELOW clears the meet and is skipped. A shop or farm trip drops the meet flag without endRoute. retargetPartyMeet also clears under SOLO_BELOW, so the job change does not log a town the next pass will reject.
- bot_harem.cpp:272 sightOf — fixed: a mob is the NM when its internal name or its packet name matches, so a shared template key no longer hides a popped NM.
- bot_ai.cpp:7517 retargetPartyMeet door — fixed: a bot already in a zone the band accepts clears the meet, except while still walking inside the town, and a town on another map process clears it, the same as formParties.
