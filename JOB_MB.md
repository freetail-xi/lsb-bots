# Job MB: missions stage (b), rank points from crystal trades (MISSION_RANK) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`.

Build exactly **stage (b) of `MR_DESIGN.md`** (section 8 (b)), on top of stage (a), which is already in this tree (`bot_mission.cpp`, `bot_mission_data.h`, `tools/build_missions.py`, `JOB_MS_NOTES.md`). Read `MR_DESIGN.md` sections 1 ("Rank points (crystals)", "Gate guards") and 8 (a)/(b), and `JOB_MS_NOTES.md`.

## What to build
- With `MISSION_RANK` on (it needs `MISSIONS`): after a rank-up, a key bot gets crystals until `profile.rankpoints` (read-only state) reaches the next mission's bar, then trades them to its home gate guard as a **stack** (the trade quantity is the whole stack, not 1). It stops at the threshold and never trades at a full bar (4000, `conquest.lua` 1275–1276). Rank 1 doesn't trade.
- **Getting crystals:** first use crystals already in inventory. Then farm them with the existing hunt/camp code: mobs in the bot's level-appropriate camps drop crystals while the bot has signet/sanction or the area conquest rules allow (check `conquest.lua` / signet in the server and cite it). Don't add new movement paths. If the bot can't get crystals within `MISSION_RANK_FARM_MINUTES` (default 60), log the reason and go back to normal play for an hour.
- **Signet:** if crystals only drop with Signet, the bot gets Signet from its home gate guard first (an NPC talk + event option, like stage (a)). Cite the event.
- Log one line on each change: `bots: <name> rank points <have>/<need>`, and `bots: <name> traded <n> <crystal> to <guard>`.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MISSION_RANK = false` and `MISSION_RANK_FARM_MINUTES = 60` to `settings/bots.lua.example`, with one-line comments, read with `settingOr`.
- Bots act only through client packets. Reading rank points and mission state is fine; writing it is not.
- Real players come first at NPCs and camps. Keep tick cost low.
- Code goes in `bot_mission.cpp` (same file as stage (a)), plus small hooks only if needed.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_MB_NOTES.md` (changes with line numbers, the crystal/signet facts with `file:line`, key-off behaviour, what you couldn't confirm) and **`JOB_MB_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key bot reaching rank 2 and logging `rank points` until it meets 2-1's bar.
