# Job MV4: travel stage 4: party gathering and camps walk like players (2026-11-28)

This worktree is `grok/job-sync` (5ab0755). The owner's decision: "Bots need to move like players, but we can slowly work on that, so some parts can remain instant." Read `MV_DESIGN.md` (copied here), section 4 **Stage 4 — `bots.MOVE_PARTY`** and section 5 (failure handling), and build it exactly: `bots.MOVE_PARTY` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`. Cover cross-zone follow of the leader, the recruit yank, the camp head-out and wipe return, split-map members (through the RC/LF handoff, from the line crossing), and the starter yank. Keep the design's "stays instant" list (Sky, Sea, Dynamis, the 50-yalm same-zone warp). Make one plan per party when the leader changes zone, not one per member per tick.

Write `JOB_MV4_NOTES.md` (each caller converted, file:line, log lines, how to test alone) and `JOB_MV4_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Freetail takes server changes as modules only.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
- The line numbers in `MV_DESIGN.md` are from an older tree (`lsb-bots-job-mx`). Find the current callers by name. Stages 1–3 (`MOVE_MISSIONS`, `MOVE_TOUCH`, `MOVE_WARPS`), the route planner `routeToZone` (`bot_route.cpp`), ships (`MOVE_SHIPS`, Jobs RT and RB), the zone-loop policy (WK4/HL) and the split-mode handoff guards (LF/WD/RC) are already built. Reuse them.
- No silent teleports: a stage that is on never falls back to `travel` quietly. A failed route uses the existing failure path (retry, Home Point, give up the errand) and logs it.
- Keep it cheap per tick: the soak runs 580–1,000 bots at about 80–100 ms a tick.
