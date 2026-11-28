# Job RB: ferries planned but not boarded; citizen trips find no path (2026-11-28)

This worktree is `grok/job-sync` (ced17bc, sync11 + TK3). From the sync11 hour report on the test server (MOVE_SHIPS, MOVE_MISSIONS, MOVE_TOUCH, MOVE_WARPS and CITIZEN_TRAVEL on):

1. **Boarding.** `rides: 19 planned, 1 boarded`. There were 6 waits, for example `waits for the whitegate ferry toward Mhaura` (Prosper, Zuzuli, Kregg) and `selbina ferry` (Cuthbert), but almost none board. Follow a ride hop end to end against the server's transport code (`/home/cocien/src/server-grokbuild`, read only: the ship handler and schedules, the docks' trigger areas or boarding events, how a player actually boards: standing in the boarding area when the ship arrives, or an NPC event, and the ticket check). Find where bots fall off (not in the boarding area when the ship departs, wrong time window, ticket missing, waiting at the hold point too long, the walk timing out, zoning into the ship zone and not handled there, or the arrival zone not continuing the route). Fix it, and log each step once: `bots: <name> boards the <ship>`, `bots: <name> missed the <ship> (<reason>)`, `bots: <name> lands in <zone>`.
2. **Citizen trips: 'no path'.** 0 visits and 6 `turns back from … (no path)`: Dieudonne from Kazham, Ermengarde from Mhaura, Fonzifanza from Jeuno. Citizens are often high level, but their characters may lack Home Points, passes and survival guides. Their city list may also include places with no route. Find why the planner has no path (missing warps, an airship-only destination with no pass, the hop cap, a route that only works through a ship that never boards). Make citizens pick only destinations they can actually reach the player way. If a citizen can't reach anything farther, a neighbouring nation's city by land always works, so prefer those.
3. **Walk data gaps still listed:** `Tavnazian Safehold -> Lower Jeuno 3`, `Beaucedine Glacier -> Aht Urhgan Whitegate 2`, `Middle Delkfutt's Tower -> Lower Jeuno 2`, `Sea Serpent Grotto 2`, `Ship Bound For Selbina Pirates -> Lower Jeuno 2`, `Heaven's Tower 2`. Handle the ones a player route exists for: the ship zone itself (a bot on the ferry continues when it lands), dungeon exits, Heaven's Tower's warps. List the rest as staying instant.

Write `JOB_RB_NOTES.md` (each item: cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Freetail takes server changes as modules only.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors. Keep it cheap per tick (the soak is at about 100 ms with 579 bots).
