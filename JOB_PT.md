# Job PT: bot pathing that holds up as bots walk to more places

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Movement is in `bot_move.cpp` (`BotPathOwner`, `makePathFind`, `settle`, `combatSpot`) and the callers in `bot_ai.cpp` (`travel()` is an instant zone change, not a walk; see `kRegroupDistance`), `bot_trade.cpp` (walks to guilds and fishing spots, gather points), `bot_shop.cpp` (NPC shops and bazaars), `bot_auction.cpp` (auction house), `bot_eg.cpp` (farm camps), `bot_citizen.cpp` (townsfolk). The server pathfinder is `src/map/ai/helpers/pathfind*`.

## Why
Bots now walk to guild NPCs, shops, the auction house, bazaar spots in Jeuno, fishing spots and endgame camps, and more jobs (crafting guides) are coming. An earlier bug sent bots to (0,0,0), off the map, from mobs with no spawn point; that is fixed with a guard at the top of `travel()`. This job makes the walking itself robust before more destinations are added.

## Step 1: audit (write it down first)
In `JOB_PT_NOTES.md`, list every place a bot is given a destination: the function, file:line, where the point comes from, and what happens if the path fails or the bot gets stuck. Note any destination that can be (0,0,0), inside a wall, on another floor, or behind a zone line.

## Step 2: build, behind `PATH_GUARD` (default false)
- **Stuck detection:** a bot that is moving but has gained less than 2 yalms toward its goal in 15 s re-paths once; after a second failure it gives up that destination, logs `bots: <name> stuck going to <what> in <zone> at x,y,z`, and goes back to choosing an activity. Count these in the census.
- **Bad points:** before walking, check the destination is on the navmesh (the server's `NavMesh` has a nearest-point / validity check; find it). If it is not, snap to the nearest valid point within 5 yalms or drop it with a log line. Never walk to (0,0,0).
- **Crowding:** bots heading to the same NPC (shop, guild, AH, moogle) stand on a ring around it, 1.5-3 yalms out, at different angles, not stacked on one spot. Bazaar sitters keep at least 2 yalms apart and never sit in a doorway or within 3 yalms of a zone line or an NPC's front.
- **Courtesy:** a bot never stops on top of a real player (within 1 yalm); it picks the next ring spot. A bot walking in a city slows to walk speed within 5 yalms of a real player. If it fits the existing code, a bot steps aside when a real player stands still facing it within 2 yalms for 3 s.
- **Height:** check `settle()` on multi-floor cities (Jeuno, Bastok Markets) — a destination on another floor must not drop the bot through the floor. If `groundBelow` can pick the wrong floor, cap it to the floor nearest the path's own y.
- **Logs:** keep them quiet: one line per give-up, and a census `path: walks N, repaths N, gave up N, snapped N`.

## Step 3: list, don't build
Write a short list of interactions and pathing cases you saw but didn't build (doors, elevators/airships, boats, lifts in Port Jeuno), so later jobs can pick them up.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while `PATH_GUARD` is off. Add it to `settings/bots.lua.example`, read with `settingOr`.
- Keep tick cost low: no full path per bot per tick; reuse the path the bot already has.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke an earlier build.
- When done, finish `JOB_PT_NOTES.md`: the audit, the changes with line numbers, the settings, assumptions, and a test plan for M1RV.
