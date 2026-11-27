# Job WK: walking fixes from the first live MOVE_MISSIONS run, plus pool-bot zone loops (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail). Read `MV_DESIGN.md`, `JOB_MV1_NOTES.md`, `JOB_MV2_NOTES.md`, `JOB_MV3_NOTES.md` (if present), `JOB_ZL_NOTES.md` and `JOB_MX_NOTES.md`.

## Live results (test server, 4050c31, 11:33–12:03, 543 bots, MOVE_MISSIONS + MOVE_TOUCH on)
- Working: pearls (25/25 Keystone, 18/18 Yamato), 109 Home Point / Survival Guide registrations, 0 duplicates, 0 errors.
- **Walking mostly fails:** 582 `mission trip started (owns movement)` but only 8 accepted and 6 complete. Route failures: 409 `same hop`, 125 `no zone line`, 6 `over the hop cap`. Mission stops: 540 `no path`, 2 `event not started`, 1 `cutscene`. Repeat starters: Hegg 50, Fenuvi 49, Fumira 48, Meina 41, Natsune 40 trips in 30 minutes. The churn raised the average tick to 87 ms.
  - **same hop:** 11:33:35.903 `Fumira walks to zone line z2z8 toward Dangruf Wadi` → `drops a point off the mesh going to mission in South Gustaberg at -605.3,33.8,-520.2` (guardWalk) → `route replanned` → 11:33:36.312 `route failed: same hop`. A replan after an off-mesh drop picks the same hop and fails at once. Fix: snap the dropped point to the nearest navmesh point (or the zone line's own mesh point), and if a hop's line is unreachable, try the next-best line to the same destination zone, then the next-best route. Only then fail.
  - **no zone line:** Asuna, Rikura and Akichi fail with `route failed: no zone line` a second after the trip starts, with no `walks to zone line`. Find out whether the zone-line table (cite its source) lacks lines out of their start zones (Caedarva Mire, Aydeewa Subterrane, Grand Palace of Hu'Xzoi, i.e. ToAU/Abyssea-era zones reached by the old instant travel), and whether the planner can't route from those zones. If a zone has no usable line, the trip should first go to the nearest zone that does, the way a player would (a Home Point warp if MOVE_WARPS is on, else walk out through whatever exit exists). Log which zones have no lines.
  - **no path** (540): find the main cause and fix it.
  - **Backoff:** after a failed trip, a bot waits 5, 10, 20, then 40 minutes (capped) before trying the same mission step again, and logs the wait once.
- **Pool-bot zone loops (key_bot = 0):** 95 `zone loop` lines from ordinary pool bots: Rorotori 19, Celette 19, Amaine 19, Loreline 16, Heleline 12, Ferris 10. The patterns are Northern/Southern San d'Oria ↔ West/East Sarutabaruta or Ronfaure, repeating about every 63 s. The guard holds them 60 s and then they loop again. Find the pool path doing this (seeking a party, joining a recruiter, party follow across towns, camp head-out) and fix the cause. Also make the guard break the cycle: after a loop, that bot drops whatever it was heading for (party, recruiter, camp) and doesn't pick the same target again for 30 minutes.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. No behaviour change with the switches off, except the pool zone-loop fix, which is a bug fix.
- Bots act only through client packets. Keep tick cost low (failed trips mustn't replan every tick).
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_WK_NOTES.md` (each root cause with `file:line`, each fix with line numbers).
