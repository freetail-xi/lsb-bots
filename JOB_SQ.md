# Job SQ: the subjob quest (fresh start, Job D) (2026-11-27)

This worktree is `grok/job-sync` (sync8 in progress). It has the `FRESH_START` switch (Job FA), the mission runner (`bot_mission.cpp`, which job unlocks and the new Beadeaux quests, Job BQ, already use), and Job GB's goal planner will mark a "subjob quest" goal as `not built yet` until this exists. Read `FS_DESIGN.md` (copied here), section 3 step 2 and section 4 "Job D", and build Job D as designed:
- A new switch `bots.SUBJOB_QUEST` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`.
- The two quests: The Old Lady (Vera in Mhaura) and Elder Memories (Isacio in Selbina). Read the server scripts in `/home/cocien/src/server-grokbuild/scripts/quests/otherAreas/` and follow them exactly: accept, the items, trades, waits and the final `unlockJob(0)`. A bot does one of them, never both: pick the one nearer its nation or its party.
- Items come the way players get them: drops in the right zones (farm runner), or vendors where they're sold. No grants.
- With `SUBJOB_QUEST` on, nothing else calls `unlockJob(0)` or grants the subjob (find every place in this module that does, and gate it).
- Expose a function the goal planner can call (for example `bots::subjobQuestStep(bot)`), and say in the notes where the planner should hook it. Job GB is being built in a parallel tree, so don't edit `bot_goals.cpp` (it isn't in this tree).
- Log lines: `bots: <name> starts <quest>`, `bots: <name> unlocks support jobs (<quest>)`.
- With the switch off, nothing changes.

Write `JOB_SQ_NOTES.md` (file:line, log lines, how to test alone) and `JOB_SQ_TEST.json`.

## The owner's decisions
- At go-live every bot (except citizens) starts at level 1 like a player and earns everything the way players do: no grants, no `addItem`, no teleports.
- Items come from vendors, drops, NMs and quests. Bots do not use the AH on Freetail (`AH_ENABLED` stays off there).
- Bots travel like players where the movement switches are on.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
