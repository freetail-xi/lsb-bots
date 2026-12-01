# Job BM: route escapes ("no line to the goal") and zone loops

Base: `grok/job-sync` at sync33 (57e2b66). Work only in this worktree. Another job, LV, may touch `bot_ai.cpp`, so prefer `bot_route.cpp` and `bot_move.cpp`.

## Background

`bot_route.cpp` (around line 4373) logs `bots: NAME route out of ZONE toward ZONE (no line to the goal)` when a bot is standing in a zone and the route search finds no zone line toward its goal, so it "escapes" through any line out. On the test server this showed up mostly in Bastok Markets. Before sync29, one bot (Cyrha) also looped Windurst Waters / Port Windurst ↔ Lower Jeuno.

## Do

1. From the test server's `map-server.log` since Nov 30 01:08, count escapes by zone and by goal, and count zone loops: the same bot crossing the same pair of zones 3+ times in an hour.
2. For the top zones, find why no line reaches the goal. Candidates:
   - a missing or wrong zone-line row or edge in `gEdges`;
   - a city edge that needs a ride or airship the bot doesn't have;
   - a goal zone with no edge from that side;
   - a mesh gap near the line.

   Fix the data or the search so the bot takes a real route. If the goal truly can't be reached on foot with what the bot owns, drop the goal with one log line instead of escaping.
3. No new movement paths, no teleports. Use the existing `routeToZone` / `MOVE_FREE` walk.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` and follow it.
- These are bug fixes: no new setting is expected. If you add one, it defaults to false.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with `build_worktree` until BUILD OK, self-review twice (/review-bugbot and bot-reviewer), fix, and build again.

## Deliverables

- The code changes.
- `JOB_BM_NOTES.md`: counts before, each cause with file:line, what you changed, what you couldn't verify, and "Self-review".
- The log lines to watch after install.
