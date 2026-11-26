# Job LG: a mass bot logout must never trip the watchdog (2026-11-25)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-lg-logout-guard`, based on
`cocien/test-batch-night` (all of last night's jobs merged, plus M1RV's build fixes). Server source:
`..\freetail-server` (read only).

## The crash (M1RV test server, 2026-11-24 22:46)
The only real player (Ddd) logged off. Shortly after, the map process was killed by the core watchdog during a mass
bot logout: hundreds of logout saves, about 160 ms each, inside ONE tick. The map stayed down until the next morning.
The same can happen on the live server.

## What to find
`bot_module.cpp` already tries to pace logouts: the over-cap branch in the tick (~line 691, one `logout` per second)
and the session block (~line 754, "One session logout a tick"). Yet hundreds ran in one tick. Find every path that
can log out or save many bots at once, and why the pacing didn't hold. Candidates to check (do not assume, read):
- `rotate(0)` (`bot_module.cpp` ~2220) logs out every free bot in a loop.
- Module or server shutdown / zone unload / idle-zone handling when no real player is left (`think`'s idle cut,
  `countRealPlayers`, `LOGOUT_GRACE`).
- The server's own paths: session expiry for bots whose socket is fake, `charutils`/`persist::flush` callers, zone
  `ZoneServer` cleanup, `CharZoneOut` / `DecreaseZoneCounter` in `..\freetail-server\src\map`.
- Job W / W2 handoff expiry (`bot_pool.cpp`) and anything that loops `online_` and calls `logout`.
- The watchdog itself: find it in `..\freetail-server\src` (what it measures, its limit, setting name).

## Fix
- Every bot logout or full character save goes through one paced queue: at most N per tick and a time budget per tick
  (stop when the budget is spent; the rest wait for the next tick). Settings `LOGOUT_PER_TICK` (default 2) and
  `LOGOUT_BUDGET_MS` (default 50) in `settings/bots.lua.example`. Pick defaults well under the watchdog limit.
- An empty server still ends with every bot logged out, just spread over ticks. Log one line when a big drain starts
  (`bots: logging out <n> bots, paced`) and one when it ends, with the time it took.
- A real shutdown of the map process (if the module gets one) may not be pacable: if so, say what happens and whether
  saves are lost or skipped; do not make shutdown hang.
- Do not change when bots log in or out (grace, cap, rotate rules); only how fast the logouts run.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `..\freetail-server`, or other folders. No git commands that change anything.
- Keep the code style around your change. Only use server functions/types you have read in `..\freetail-server`.
- Write `JOB_LG_NOTES.md`: the root cause (file:line, with the evidence), each change (file:line), what the watchdog
  is and its limit, and a test plan for M1RV: 300+ bots online, the only player logs off, expect the drain log lines,
  no watchdog kill, and the map still up after. Plus an "Assumptions" list of anything you could not check.
