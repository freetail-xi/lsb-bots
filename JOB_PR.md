# Job PR: two leftovers from the sync15 soak (2026-11-28)

This worktree is `grok/job-sync` (8f3e310, sync15). The sync15 hour was good: 73 ms average at 1,000 bots, 91 route failures, no bots stuck in [S] zones, and Famiglia partying. Two things are still wrong:

1. **Citizens in Jeuno still turn back:** 3 'turns back (no path)' from Jeuno (Dieudonne, Cuthbert, Fonzifanza) against 1 visit. PQ's reachability list (`footReach`, the cached planner answer per home) still offers towns from Jeuno that the real walk can't finish. Compare the reachability answer and the real `routeToZone` for Lower Jeuno to each offered town: the Jeuno zones (Lower, Upper, Port, Ru'Lude) and their exits, the hop cap and the walk time across the city. Make them agree (use the same search, or validate each cached town with one real plan at startup), and drop towns that fail.
2. **Chocobo's Wounds accepted twice:** 94 'job quest wounds accept' lines in the hour, mostly in pairs, so about 47 bots accepted twice. One 'wounds feed 2'. Find why a bot that already accepted the quest accepts again (on relogin? a trip reset? the quest status check reading the wrong log or bit?). Make the accept step check the quest's real status, so each bot accepts once and goes on to the feeds.

Write `JOB_PR_NOTES.md` (each item: cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Name local positions `standAt`. Compare a `std::optional` with `has_value()`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
