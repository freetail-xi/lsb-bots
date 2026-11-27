# Job WK3: walking round 3, a time-boxed warp fallback plus the remaining walk bugs (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail). Read `JOB_WK2_NOTES.md`, `JOB_WK_NOTES.md`, `JOB_MV1_NOTES.md`–`JOB_MV3_NOTES.md` and `JOB_ZL_NOTES.md`.

## Live results (802c2a3, 14:26–14:56, 543 bots, MOVE_* on)
Better: pool loops went from 71 to 3, each caught once and not repeated; the first real walked mission (Werdun windurst 2, 796 s); snap 98, next-best 15, route-out 32; warps 17 (3000 gil); worst tick 681 ms (from 765).
Still open: `route failed` no zone line 17, same hop 13; `mission stopped` no path 31, event not started 11; trips per bot up to 8 (Asuna).

## 1. New: time-boxed fallback (owner: "some parts can remain instant")
Behind `MOVE_FALLBACK_SECONDS` (default 60; 0 = off), for a bot on a mission/hourglass/bag trip with `MOVE_MISSIONS` on:
- If the walk makes no progress toward the current hop (distance to the hop target not reduced by at least 5 yalms) for `MOVE_FALLBACK_SECONDS`, or the route fails (`no zone line`, `same hop`, `no path`, `stuck`), the bot doesn't drop the trip. Instead:
  1. If `MOVE_WARPS` is on and it has a registered Home Point or Survival Guide nearer the goal, it warps there the player way (paying the cost) and walks on from there.
  2. Otherwise it takes **one instant `travel()` hop** to the next zone on its plan (or straight to the goal zone if no plan exists), and walks on from there.
- Log each fallback: `bots: <name> walk fallback <warp|instant> <from zone> -> <to zone> (<reason>, <seconds>s)`. This list is how the owner sees where walking still breaks.
- At most 3 fallbacks per trip; after that, the rest of the trip is instant (log once).
- With `MOVE_FALLBACK_SECONDS = 0`, behaviour is as today.

## 2. Remaining bugs
- **`event not started` retry doesn't run or log:** 11 stops and 0 wait/retry lines (14:31:58 Nyyhe, 14:32:26 Hegg, 14:32:40 Meina, 14:32:51 Blosk). Find why WK2's wait-for-zone-load + talk-range + 2 retries isn't reached, fix it, and log each retry.
- **No `backoff` lines** although trips per bot stay low: make the backoff log fire.
- **[S] zones:** Hanata got stuck in Beadeaux [S] at -300.1,1.5,96.0, the very point it had just snapped a zone line to (14:27:40); Lulururu in La Vaule [S] at 240.0,-0.3,20.0; Akichi and Hanata routed out of Pashhow [S] and Beadeaux [S] with `no line to the goal`. Bots on a nation mission (pre-WotG content) shouldn't be routed through past [S] zones at all: exclude [S] zones from mission routes unless the goal is in one, and treat a bot that starts in an [S] zone as needing a route out (fallback 1 applies).
- **Fumira stuck in North Gustaberg** at -697.0,92.2,311.8: check the snap/stand logic on cliffs (a navmesh point with a large height difference).
- **Survival guides:** 3 stuck, 0 skipped. Make an unreachable guide count as skipped after one stuck event, as WK2 meant.
- **One `Duplicate entry` on `accounts_parties` came back** (0 on sync2–4). Find the remaining invite path that skips `groupedWith` (likely a new WK2 path: the follow/recruit after a zone-loop drop, or the JP3 make-room invite) and guard it.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MOVE_FALLBACK_SECONDS = 60` to `settings/bots.lua.example` (one-line comment).
- Bots act only through client packets (the instant hop is the existing `travel()`, as the owner allows). Keep tick cost low: progress checks once per second per walking bot.
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_WK3_NOTES.md` (root causes with `file:line`, fixes with line numbers).
