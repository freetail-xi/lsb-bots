# Job RT: fill the walk data gaps: ships, airships and the long routes (2026-11-28)

This worktree is `grok/job-sync` (e98376f). The bots travel like players where the movement switches are on (`MOVE_MISSIONS`, `MOVE_TOUCH`, `MOVE_WARPS`; Jobs MV1–3, WK2–4; the route planner in `bot_route.cpp`). `MV_DESIGN.md` (copied here, if present) is the design. The owner's rule: "Bots need to move like players, but we can slowly work on that, so some parts can remain instant."

The sync8 soak logged 21 `bots: walk data gap A -> B (no zone line)` in an hour. Most were **-> Lower Jeuno from Yuhtunga Jungle, Upper Delkfutt's Tower, Spire of Vahzl and Spire of Dem**, plus **Windurst Walls -> Norg**. These fall back to an instant hop.

## What to build (behind `bots.MOVE_SHIPS`, default false, in `settings/bots.lua.example`; `FRESH_START` forces it on)
1. Find why each reported pair has no route: a missing zone-line row, a one-way exit, a zone reachable only by ship, airship, Teleport crystal or warp (the Spires, Delkfutt's upper floors, Norg from Windurst), or a gap in the zone graph. Use the server's data (`zonelines` and `zone_line` SQL, the transport tables and schedules, the Spire and Delkfutt exits, `scripts/zones/*/npcs` for ferry and airship NPCs; `/home/cocien/src/server-grokbuild`, read only).
2. Add the player ways to the route planner:
   - ferries: Selbina–Mhaura, Mhaura–Whitegate, Bibiki Bay and others, by their real schedule: buy the ticket, wait at the dock, ride, get off;
   - airships with an Airship Pass (the pass is earned by its quest, so without it the bot takes the long way or the leg stays blocked);
   - Home Point and Survival Guide warps the bot has registered (already in MOVE_WARPS);
   - for dungeons like the Spires and Upper Delkfutt's, the real way out (the exit's zone line, or a warp the bot has) instead of a hop.
3. Whatever still has no player route stays an instant hop for now, but logs once per pair per hour as `bots: walk data gap A -> B (<reason>)`, so the census shows what's left.
4. Keep it cheap. Precompute the graph edges at startup; a ship wait is a timed state, not a per-tick search. The soak is at about 200 ms per tick with ~575 bots.
5. With the switch off, nothing changes.

Write `JOB_RT_NOTES.md` (each reported pair: cause and fix; file:line; log lines; how to test alone) and `JOB_RT_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
- No grants (tickets are bought with the bot's gil, passes are earned), and no silent teleports beyond what the instant list already allows.
