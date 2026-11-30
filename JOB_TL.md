# Job TL: idle bots live in the cities: some walk around, some sit AFK, some bazaar (2026-11-28)

The owner: **"maybe we should have the bots wander around the cities randomly when they're not doing anything. Keep some still to simulate AFK and bazaaring."**

Today a bot with nothing to do in a city mostly holds an idle stand (bot_ai.cpp ~15304 and the stand code), and only solo field bots `wander` (bot_ai.cpp:2065). Group members gather in their home city (`KEY_HOME`, `JP_HOME`, `WINDY_HOME`, `HAREM_HOME`), and the EG2 farm parties already sell from bazaars in Jeuno.

## Behaviour
Switch `TOWN_LIFE` (default **false** = today's behaviour). When true, a bot that is idle in a city or town (no errand, party, trip, event, shop or craft trip, and not a citizen, which has its own routine) picks a **mood** for a while (15–60 minutes, random, then picks again):
- **Walking (about 55%):** walk between the city's real points of interest: the auction house, mog house entrance, home point crystal, guild and shop counters, the chocobo stable, airship and ship docks, the main plaza, gates to the field. Pause 30 s to 5 min at each (look at the AH, stand by the crystal), sometimes `/sit` briefly. Walk at normal speed on the navmesh; no sprinting through crowds.
- **AFK (about 25%):** stand or `/sit` still at a natural place (near the AH, mog house, home point, a wall, a corner), and don't move or answer most chat for the mood's length. Sometimes set the AFK flag the way a player's `/away` does, if the client packet path supports it (check; no core edits).
- **Bazaar (about 20%):** only a bot that owns sellable items: put real items from its own bags up at sensible prices (reuse the EG2 bazaar code and pricing), stand at the era's bazaar spots (Lower Jeuno by the AH and Port Jeuno near the airship gate; in Bastok Markets, Southern San d'Oria and Windurst Woods near their AH), and stay put. A bot with nothing to sell picks walking or AFK instead.
- Group members idling in their home city follow the same moods, but don't drift off on event nights before the event (job ES's gathering).

## Points of interest
Build a small per-city table of points (name, zone, x/y/z on the navmesh), covering the three nations' cities, the Jeuno areas, Selbina, Mhaura, Kazham, Norg, Rabao and the Tavnazian Safehold. Take positions from the server's NPC data (`npcs` / `npc_list`, the AH, mog house exit and home point NPCs) and check each is reachable with `findClosestValidPoint`. Keep it in a data file or header, like the camp table.

## Cost and rules
- **No per-tick path cost:** choose the next point only when the last walk ends; walks go through the path budget (`PATH_BUDGET_MS`). Only animate walking when a real player is in that zone (with QUIET_ZONES, empty zones can stay as they are); otherwise just advance the mood timer.
- Spread out: no more than a few bots at the same point at once; bazaar spots have a cap and spacing like real ones (no stack of 20 bots on one tile).
- Real players first: don't stand on the AH counter or block a door or NPC a real player is using; move aside if a real player comes within 2 yalms of an NPC the bot is blocking.
- Gameplay, not chat: no new chat lines (the owner has personalities on the back burner). An AFK bot ignores most chat; others answer as they do now.
- A log line once per mood pick (debug level), and a minute-line count of moods per city.

Don't touch: party forming and `askSeekers` (job PB2), the Harem fight path (HP), help requests (HH), event schedule (ES), the player follow bug (PF). Keep your hooks into the idle stand small and note them.

Write `JOB_TL_NOTES.md`: the idle cases found (`file:line`), the moods and their odds, the city table and how it was checked, settings (`TOWN_LIFE`, `TOWN_WALK_PCT` 55, `TOWN_AFK_PCT` 25, `TOWN_BAZAAR_PCT` 20, `TOWN_BAZAAR_MAX` per spot) added to `settings/bots.lua.example` and `BOTS_GUIDE.md`, and a test (with `TOWN_LIFE` on, a player in Lower Jeuno sees bots walking between the AH and the crystal, some sitting still, and a few bazaars by the AH).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.
