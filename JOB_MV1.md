# Job MV1: travel like players, stage 1, missions walk zone lines (MOVE_MISSIONS) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`.

Build **Stage 1 of `MV_DESIGN.md`** (section 4, "Stage 1 — bots.MOVE_MISSIONS") in this tree, which has missions stages (a)–(c). Read `MV_DESIGN.md` sections 1–5 and `JOB_MS_NOTES.md` / `JOB_MC_NOTES.md` (the mission runner's `goTo` and `walkZoneIn`).

## Owner decisions
- "Bots need to move like players but we can slowly work on that so some parts can remain instant." This stage converts only missions (and the hourglass cross-zone step) to walking through zone lines. Everything else stays on instant `travel` for now.
- Design answers: **the era module isn't loaded** on Freetail, so Home Points are fair game in later stages. Tune tick caps for **~550 bots online**. The mission hop cap is **30 minutes**, not 15. A 1-1 that crosses a nation should finish, not fail.
- Other open questions (death homepoint, airship pass, outposts, ferries, same-zone WarpTo) are for later stages; don't touch them here.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MOVE_MISSIONS = false` to `settings/bots.lua.example` (one-line comment); it needs `MISSIONS`.
- New code goes in `bot_route.cpp` / `bot_route.h` at the module root (not `src/`), plus the small hooks the design lists. Use the existing walking/pathing (`guardWalk`, PATH_GUARD) and zone-line data; no instant move as a silent fallback while `MOVE_MISSIONS` is on. On failure, follow `MV_DESIGN.md` section 5, and log it.
- Bots act only through client packets. Real players come first. Keep tick cost within the design's caps (plans computed off-tick or cached; the zone graph is precomputed once).
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_MV1_NOTES.md` (changes with line numbers, the zone-line data source with `file:line`, key-off behaviour, what you couldn't confirm) and **`JOB_MV1_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key bot walking to a zone line during 1-1 (no 2-second finish), plus a check that no `zone loop` line appears.
