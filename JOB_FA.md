# Job FA: fresh start, Job A of FS_DESIGN.md: reset SQL and the FRESH_START master switch (2026-11-27)

Module: this worktree (lsb-bots). Server source, read only: `/home/cocien/src/server-grokbuild` (current Freetail). Build **Job A in `FS_DESIGN.md`** (section 4, plus section 1 "The reset" and section 2 "Grants that stay off").

## Owner answers that change the design
- `CATCH_UP` is OFF under `FRESH_START` (forced off, whatever bots.lua says).
- The server cap will be **75**; bots match it (the card stops at 75; no 99).
- **Citizen bots are left out of the reset** (they keep their level and role). Their "visit other cities and towns" is a later job; don't build it here.
- Every other bot (pool, Keystone, JP) is reset.
- Bots keep playing with no real player online (that's a later planner/scheduler job; just don't make anything here depend on a real login).
- Starter-zone crowding is solved server-side (more mobs, faster respawns), not by pacing bots, so leave pacing out.

## Deliver
1. `FRESH_START` (default false) in `bots.h` / `settings/bots.lua.example`: when on, it forces the player-way paths: no creation at pool level, no `CATCH_UP`, no `capAllSkills`, no direct spells/rolls (they come with Job C), `PLAYER_JOBS`, `PLAYER_BAGS`, `PLAYER_ITEMS`, and `MOVE_MISSIONS` + `MOVE_TOUCH` + `MOVE_WARPS` treated as on. One helper, e.g. `freshStartOn()`, that the existing switch helpers consult.
2. The bot's **card**: stored once from the current pool definition before the reset (new `bot_pool` columns via the existing `ensureSchema` pattern: card main job/level, card sub job/level; never overwritten by the reset), so the goal planner (Job B) can read it.
3. The **reset SQL** as a separate, re-runnable script in the server repo layout used for the Keystone/JP SQL (`/home/cocien/src/server-key-bots/modules/bots/`; write it there as `fresh-start-reset.sql` + a read-only `check-fresh-start.sql` dry-run), exactly per FS_DESIGN section 1 (levels, jobs, sub, gear, inventory, gil, skills, spells, key items, missions/rank, fame, quests, home points, start city by nation, bag size), **excluding citizens**, and filling the card columns first. A header comment with the backup command to run before it.
4. With `FRESH_START` off, nothing changes.

## Rules
Work only in these two folders. Don't push or commit. Don't touch `settings/bots.lua`. Client packets only for in-game actions; the SQL is run by the manager with the map stopped. Never launch the game. You can't compile here; the manager compiles after you. Write `JOB_FA_NOTES.md` (every change with `file:line`, what the SQL touches table by table, key-off behaviour).
