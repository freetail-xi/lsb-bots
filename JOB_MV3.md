# Job MV3: travel like players, stage 3, Home Point and Survival Guide warps (MOVE_WARPS) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail).

Build **Stage 3 of `MV_DESIGN.md`** (section 4, "Stage 3 — bots.MOVE_WARPS") on top of stages 1–2 (`MOVE_MISSIONS`, `MOVE_TOUCH`; `bot_route.cpp`, `JOB_MV1_NOTES.md`, `JOB_MV2_NOTES.md`) and ZL (`JOB_ZL_NOTES.md`: `travel()` has one owner during a mission trip), all in this tree.

## Decisions
- The era module isn't loaded, so stock Home Point and Survival Guide teleports apply. The bot pays the real cost (gil, or Survival Guide tabs/gil as the script charges) from its own funds; with too little, the route walks instead.
- Use a warp edge only to a crystal or guide the bot has registered (stage 2). Never change the death homepoint.
- Airships, chocobos, ferries and outposts are later stages: no edges for them here.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MOVE_WARPS = false` to `settings/bots.lua.example` (one-line comment); it needs `MOVE_MISSIONS`.
- Bots act only through client packets (talk, menu option). No instant move as a silent fallback while the switch is on; on failure follow `MV_DESIGN.md` section 5.
- Real players come first at crystals. Keep tick cost within the design's caps.
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_MV3_NOTES.md` (changes with line numbers, the warp menus/options/costs with `file:line`, key-off behaviour) and **`JOB_MV3_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key bot warping by Home Point during a mission and paying for it.
