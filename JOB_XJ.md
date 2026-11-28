# Job XJ: the seven expansion jobs and their doors (fresh start, Job F) (2026-11-27)

This worktree is `grok/job-sync` at sync8 (34074ec): FRESH_START, the GB goal planner (`bot_goals.cpp`), the mission runner with job unlocks (`ju::kSteps`, PLD–SMN), BQ, and SQ's subjob quest. Read `FS_DESIGN.md` (copied here), section 4 "Job F", and build it:
- `bots.JOB_UNLOCKS_EX` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`. Don't change `ENABLE_TOAU`, `ENABLE_WOTG` or `ENABLE_SOA`; when one is off, that job's goal is blocked with a reason.
- One access chain per expansion: the Aht Urhgan boarding permit (by the item turn-ins of The Road to Aht Urhgan, not the 500000 gil skip, unless the bot already has the gil), the Cavernous Maws for WotG, and the Adoulin entry for SoA. Then the seven quests: BLU, COR, PUP, DNC, SCH, GEO, RUN. Follow the server scripts in `/home/cocien/src/server-grokbuild/scripts` exactly.
- These are for any bot whose card names the job (pool or cohort). Use the same gate the PE job uses for pool bots: `endgameBot(bot) || settingOr<bool>("bots.POOL_ERRANDS", false) || freshStartOn()`.
- Wire the jobs into `bot_goals.cpp` (`unlockHasRunner`) so these goals are no longer `not built yet` when the switch is on.
- Log lines: `bots: <name> starts <access chain>`, `bots: <name> unlocked <job>`, `bots: <name> <job> blocked (<reason>)`.
- With the switch off, nothing changes.

Write `JOB_XJ_NOTES.md` (file:line, log lines, how to test alone) and `JOB_XJ_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Items, gil and travel come the way players get them: vendors, drops, NMs, quests, walking where the movement switches are on. No grants, no `addItem`, no silent teleports. No AH on Freetail.
