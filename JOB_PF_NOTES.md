# Job PF notes: a bot invited by a real player in another zone never came

Grok's first pass was cut off by the Cursor usage limit. Claude finished the job and its review fixes (2026-11-29).

## Cause
The likeliest cause is `bot_route.cpp` `paused()`. A bot with a leftover battle target (from the half-second pool party with Slerk, or a pull it had picked) counted as "in a fight" even with auto-attack off. `routeToZone` returned Moving every tick without stepping, so there was no walk, route or zone line, which matches the log. A second path: a bot kneeling to rest when it joined returned from `think` before `walkToRealLeader` ran.

## Changes
- `paused(PChar, realFollowWalk)`: for a walk to a real player, only an engagement or death pauses it. Every other trip keeps the old rule (a battle target pauses), so mission and citizen walks don't step onto a zone line mid-cast.
- `think`, the healing branch: a kneeling bot stands to follow only when the real leader is in another zone, or more than 40 yalms away with no camp. A leader out pulling a few yalms away leaves the kneel alone.
- `notePlayerFollow`: joining a real player also clears the pool party-meet plan (`clearPartyMeet`). It already cleared the recruit row, head-out, return camp, shop, auction and bazaar.
- `walkToRealLeader`: every failure logs once ("follow to X did not start"). A failed real-player walk starts a stall clock and takes the existing instant hop only after `MOVE_FALLBACK_SECONDS` (default 60), then at most that often. A fight or an active walk resets the clock.
- Closed-trip rules (`doFallback`, the rest hold in `routeToZone`) let a real-player follow take the instant hop. Pool and party walks still never do.
- Path budget: one real-player follow search per tick may start past a spent `PATH_BUDGET_MS`, so it can't be starved for good. Any more wait as before.
- Chat that contradicted state:
  - The greet says "on my way" while still walking.
  - A camp, rest or stay order to a bot in another zone gets "on my way" instead of "camping here" (`bot_orders.cpp`).
  - No AFK aside in the first 10 minutes with a real player.
  - "eta", or "how long/how far" with a word about arriving, gets an ETA.
- Parked, per the owner's priority: persona and pet text ("carbuncle says hi"). The personality line and pet prompt edits were reverted.

## Test
A real player in Valkurm Dunes invites a bot in Konschtat Highlands. Within a few minutes the log shows the bot's route lines and a zone change to Valkurm, it reaches the player, and it says "on my way" (not "camping here") while walking. If the route can't start, "follow to Valkurm Dunes did not start" is logged once, and after 60 s "walk fallback instant ... (follow, 60s)".
