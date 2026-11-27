# Job MC: missions stage (c), 2-1 and Journey Abroad without the BCNM (MISSION_ABROAD) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`.

Build **stage (c) of `MR_DESIGN.md`** (section 8 (c)) on top of stages (a) and (b), which are already in this tree (`bot_mission.cpp`, `bot_mission_data.h`, `tools/build_missions.py`; read `JOB_MS_NOTES.md` and `JOB_MB_NOTES.md`). Read `MR_DESIGN.md` sections 2–5 (the 2-x rows and "2-3, both foreign nations") and 8 (c). The 2-3 BCNM fights are stage (d), so don't build them here: stop the trip at the BCNM step and log it.

## Owner rule: items come the way players get them
Bots get every item the same way a real player does. No shop rows, SQL or GM grants. The owner, on design question 1: **"The shields come from a notorious monster."** So:
- **Parana Shields** (Windurst-first leg): find which NM drops them on this server (`sql/mob_droplist.sql` / the mob's pool and spawn, `scripts/zones/*/mobs/*.lua` for its spawn conditions: lottery, placeholder, time). The bot camps that NM's placeholder or spawn point with the existing hunt/camp code (no new movement path), kills it, and keeps trying until it has the shields it needs. Cite the drop rate and spawn rules.
- **Mythril sand** (Bastok-first leg): get it the way players do (mining with a pickaxe at a mining point that yields it, through the existing HELM gathering code; add the data row for the right zone/point if HELM's table lacks it, since that's data about where the game already gives it, not a grant). If the server has another player path (a vendor that really sells it, a mob drop), say which you chose and why.
- Support both legs, and choose the order per bot by which item it can get sooner (it already holds one, or is near the NM or mining zone).
- If an item truly can't be got by any player path on this server, stop the trip, log `bots: <name> mission blocked: <item> has no player source`, and say so in the notes.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MISSION_ABROAD = false` to `settings/bots.lua.example` (one-line comment); it needs `MISSIONS`.
- Bots act only through client packets: talk, event option, trade, travel and fights with existing code. Reading mission state is fine; writing it is not.
- Real players come first everywhere (NPCs, NM claims: never claim an NM a real player is fighting or waiting for in the same zone, and yield the placeholder camp if a real player arrives). Keep tick cost low.
- Code goes in `bot_mission.cpp` (and the data/generator), with small hooks only if needed.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_MC_NOTES.md` (changes with line numbers; every item's player source with `file:line`; key-off behaviour; what you couldn't confirm) and **`JOB_MC_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a rank-2 key bot accepting 2-3, getting its leg's item and reaching the first foreign nation's BCNM step.
