# Job JU: job unlocks the way players earn them (PLAYER_JOBS) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail, with LSB's YAML enums).

## The owner's decision
Bots get things the way players do. Today a bot changing job gets the new job unlocked at level 1 for free (`bot_gear.cpp` `ensureLevel`, ~873/880; see `JOB_GR_NOTES.md` "Non-item grants", and Job JC's job changes). The owner approved converting job unlocks to the player way: that's this job.

## What to do, behind `PLAYER_JOBS` (default false)
- With it on, a bot never gets a job unlocked by code. To take a job it doesn't have, it does that job's real unlock quest on this server (the six starting jobs are already unlocked; the advanced jobs PLD, DRK, BST, BRD, RNG, SAM, NIN, DRG, SMN, BLU, COR, PUP, DNC, SCH, GEO, RUN each have an unlock quest: find each one's script in `scripts/quests/`, its requirements (level 30, items, fights) and its steps), using the existing step runner in `bot_mission.cpp` (talk, trade, event options, fights through the BCNM/NM kinds) and items the player way (`PLAYER_ITEMS` paths).
- Build the data generically (one table, as missions do), and **implement the unlock quests for PLD, DRK, BST, BRD, RNG, SAM, NIN, DRG and SMN in this job**. List the rest with what they need, for a later job.
- Only key bots (`endgameBot`) run unlock quests in this job. With `PLAYER_JOBS` on, a pool bot only changes to jobs it already has.
- With `PLAYER_JOBS` off, everything is exactly as before.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `PLAYER_JOBS = false` to `settings/bots.lua.example` (one-line comment).
- Bots act only through client packets. Reading quest/job state is fine; writing it is not. Real players come first at NPCs and NMs.
- Movement: whatever the step runner uses. Keep tick cost low.
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_JU_NOTES.md` (each quest: NPC, steps, items, fights and events with `file:line`; key-off behaviour; what's left for later) and **`JOB_JU_TEST.json`** (vana-tester format, see `JOB_KA.md`).
