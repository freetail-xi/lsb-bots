# Job MV2: travel like players, stage 2, register Home Points and Survival Guides on the way (MOVE_TOUCH) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail, with LSB's YAML enums; see `JOB_PORT_NOTES.md`).

Build **Stage 2 of `MV_DESIGN.md`** (section 4, "Stage 2 — bots.MOVE_TOUCH") on top of stage 1 (`MOVE_MISSIONS`, `bot_route.cpp`, `JOB_MV1_NOTES.md`), which is in this tree.

## Decisions
- The era module isn't loaded on Freetail, so the stock Home Point and Survival Guide scripts apply. Read the current scripts in the server tree and cite them.
- **Don't change a bot's death homepoint** when it touches a crystal: answer only the registration part of the Home Point menu, and decline or cancel any "set home point" choice. (The owner hasn't decided; keep the creation homepoint.)
- At most one registration detour per hop, within a 2-minute walk, never into a crowd: skip it if a real player is within 6 yalms of that crystal or guide.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MOVE_TOUCH = false` to `settings/bots.lua.example` (one-line comment); it needs `MOVE_MISSIONS`.
- Bots act only through client packets (talk, event option). Reading `hasTeleport` state is fine; writing it is not.
- Keep tick cost low: the detour check runs once per hop, not per tick.
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_MV2_NOTES.md` (changes with line numbers, the Home Point / Survival Guide events and options with `file:line`, key-off behaviour) and **`JOB_MV2_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key bot registering a city crystal during a mission walk, with no warp and no homepoint change.
