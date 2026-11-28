# Job CR notes

`bots.CROWD` spreads fresh level-1 logins across the three nations and both starter zones of each. Below `SOLO_BELOW` those bots hunt with no real player in the zone, on camps in both zones, and they do not all take the same mob. Party bands are unchanged: from level 10, PB still walks them to the Dunes. `FRESH_START` forces the switch on. With it off, login choice, placement, and hunting stay as they were.

`settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## Switch

`bots.h:585-588` `crowdOn`: `FRESH_START` or `bots.CROWD`. Default false, `settings/bots.lua.example:67`.

## Logins

A level-1 pool bot is not logged in when doing so would put that nation over about a third of the level-1 bots already standing in starter zones. The test is `(count + 1) <= (total + 3) / 3`, which is `ceil((total + 1) / 3)` (`bot_module.cpp:1571`). San d'Oria, Bastok, and Windurst are counted from who is actually in West/East Ronfaure, North/South Gustaberg, and West/East Sarutabaruta, including a level 1 whose zone-in has not finished (`bot_module.cpp:1486-1518`). A level 1 still in a city does not count.

The nation's `chars.nation` comes with the pool load (`bot_pool.cpp:533`, `bot_pool.cpp:545`, `bots.h:885`), so the check is not a query per name.

Extras stay in the queue. The 3-minute wait (`bot_module.cpp:54`) starts for one level 1 from the set who would have been logged in this pass (`bot_module.cpp:1605-1628`), not for every over-cap name in the scan. When that wait runs out, that bot may log in on that pass even if the nation is still ahead; the stamp is then dropped (`bot_module.cpp:1632`). A nation that has room again drops its stamps (`bot_module.cpp:1574`). One login per `LOGIN_INTERVAL`, same as before. While a lighter nation still has someone on the shortlist, that nation is the one logged in (`bot_module.cpp:1636`).

Cohorts and citizens still log in on their own path. They are not held in this queue.

## Both zones, and not one mob

Login placement for anyone under `SOLO_BELOW` uses the lighter of that nation's two zones, then a spawn with fewer bots within 40 yalms (`bot_world.cpp:505`). The same helper is what a dry solo walks to (`bot_ai.cpp:3281-3285`) and what a free under-10 solo roams to (`bot_ai.cpp:5150-5157`). A bot already in a zone stays there unless the other zone has at least two fewer bots, so they do not swap every look. Crossing a zone line still goes through `travel()`, so `MOVE_MISSIONS` (forced on by `FRESH_START`) walks it.

Zone counts and camp lists are rebuilt every 4 seconds, not once per bot (`bot_world.cpp:143`). A bot already committed to the other zone counts there: the travel target while it is zoning, or the zone-line walk's goal (`bot_world.cpp:182-203`). Picks since the last rebuild are remembered, so one tick does not send the whole wave at the zone that was empty when the list was built. A bot who stays is not added on top of the zone it already stands in (`bot_world.cpp:522-526`).

Claim checks for these solos read one mob snapshot per zone, refreshed every 4 seconds (`bot_ai.cpp:1642-1716`). Engaged, owned, dead, and unspawned mobs are closed on that list. A real player standing within `PLAYER_LEEWAY` is taken from the same pass, and the one mob the bot would take is checked again with `leaveForPlayers` before it is returned (`bot_ai.cpp:1772`). The bot then holds that mob for 45 seconds (`bot_ai.cpp:1643`, `bot_ai.cpp:1778`) so the next bot picks a different one. The hold is dropped when this bot stops going after it: focus cleared, another fight, death, zone change, or logout (`bot_ai.cpp:6679`, `bot_module.cpp:3247`). The hunt look is still the old 8–25 seconds per bot. With the switch off, `huntTarget` still walks the zone and calls `leaveForPlayers` as before (`bot_ai.cpp:1819`).

`SOLO_ACTIVE` or `CROWD` lets a bot under `SOLO_BELOW`, alone in a starter zone, hunt with nobody else there (`bot_module.cpp:1132-1133`). `CROWD` off leaves that line as `SOLO_ACTIVE` alone.

## Census

Once an hour, three lines. The first is an hour after the switch is first seen (`bot_world.cpp:956`), from the module tick (`bot_module.cpp:953`).

```
bots: crowd San d'Oria: 8 in starter zones (West Ronfaure 5, East Ronfaure 3)
bots: crowd Bastok: 7 in starter zones (North Gustaberg 4, South Gustaberg 3)
bots: crowd Windurst: 6 in starter zones (West Sarutabaruta 3, East Sarutabaruta 3)
```

The count is every pool bot standing in those zones, not only level 1. With the switch off the function returns before any line.

A level 1 whose zone-in has not finished is counted with the zone it is going to (`bot_module.cpp:1495-1504`).

While a nation is over the cap:

```
bots: San d'Oria level 1s wait (2 in starter zones, 3 online)
```

That line is once per nation per 3 minutes (`bot_module.cpp:1586`). Placement is the existing line, which names the zone:

```
bots: <name> solos in West Ronfaure (level 1)
```

## How to test alone

Set `CROWD` true (or `FRESH_START` true, which forces it). Leave `SOLO_BELOW` at 10 and `HUNT` true. `KEEP_ONLINE` true if no real player will be on. Do not change `BOT_PARTIES` or the party table.

About 30 level-1 bots, mixed nations, nobody else online.

- Logins stay `LOGIN_INTERVAL` apart (8 seconds in the example).
- `solos in` uses West and East Ronfaure, North and South Gustaberg, and West and East Sarutabaruta. A nation does not take the whole wave: after one nation is ahead of about a third, its level 1s log `level 1s wait` and the next login is another nation.
- Three minutes later, if that nation is all that is left in the queue, those names log in anyway, still one per interval.
- Under 10, with no real player in the zone, they hunt and `moves on to find prey` instead of standing idle. Two bots at the same camp take different mobs.
- A bot who hits 10 is PB's problem. They form at the Dunes gathering spot. Nothing in this job changes that.
- An hour after the process sees the switch, the three `bots: crowd ...` lines show both zones of each nation.

Switch off (`CROWD` false and `FRESH_START` false): no wait line, no crowd census, level-1 logins follow the old job mix, and a solo in a starter zone hunts only when `SOLO_ACTIVE` already said so.

## Review fixes

- `bot_module.cpp` nation-cap timer (important): fixed. The 3-minute wait is stamped on one level 1 from the set who would have been logged in this pass (`bot_module.cpp:1627`), so one scan no longer arms every over-cap name at once.
- `bot_module.cpp` expired `crowdWait_` (important): fixed. A stamp that has run out is dropped at the end of the pass (`bot_module.cpp:1632`), and any stamp is cleared when that nation has room again (`bot_module.cpp:1574`), so a later over-cap episode waits on its own.
- `bot_module.cpp` pool level (important): not a bug. `PoolEntry.level` is written from `GetMLevel()` on logout (`bot_module.cpp:3254`), on handoff (`bot_module.cpp:2892`), on regear (`bot_module.cpp:1102`), and after catch-up (`bot_module.cpp:2641`). A bot that reached level 6 and rotated out is not still stored as level 1.
- `bot_world.cpp` zone ping-pong (important): fixed. Counts follow the committed zone (travel target or walk goal, `bot_world.cpp:182`) across the 4-second rebuild, and a bot who stays is not added to `pending` as well (`bot_world.cpp:522`).
- `bot_ai.cpp` weak camps (important): fixed. The spawn fallback also requires `m_minLevel` no lower than the bot's level minus 6 (`bot_world.cpp:121`), the same floor `crowdPick` uses.
- `bot_ai.cpp` `leaveForPlayers` (important): fixed. The snapshot stays the pre-filter, and `leaveForPlayers` runs once on the chosen mob before it is returned (`bot_ai.cpp:1772`).
- `bot_ai.cpp` crowd hold (nit): fixed. The reserve is dropped when `focusTarget` no longer matches, when the bot is dead, zoning, or fighting something else (`bot_ai.cpp:6679`), and on zone change and logout (`bot_module.cpp:2668`, `bot_module.cpp:3247`).
- `bot_module.cpp` pending zone-in (nit): fixed. A level 1 whose zone-in is not finished is counted by the starter zone it is going to (`bot_module.cpp:1495`).
