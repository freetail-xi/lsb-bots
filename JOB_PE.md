# Job PE: pool bots run missions, quests and the Gobbiebag (fresh start, Job H) (2026-11-27)

This worktree is `grok/job-sync` (sync8 in progress). Read `FS_DESIGN.md` (copied here), section 4 "Job H". The owner's decision: **all bots do missions and quests, how much depending on role and personality** (a blacksmith may skip most of the nation missions). Today only cohort bots (`key_bot` 1–4, `endgameBot`) keep a mission trip or walk the Gobbiebag. Job GB added a per-bot mission appetite (`bot_goals.cpp`: none, some, all) and marks pool missions, pool unlocks and the pool Gobbiebag as `not built yet`.

Build Job H:
- `bots.POOL_ERRANDS` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`.
- Pool bots (`key_bot` 0) run nation missions per their mission appetite (`onMission`/`missionBot` and the gate in `bot_mission.cpp`), the job-unlock quests their card needs (`JOB_JU_NOTES.md` rows; BST is being done by Job BS in parallel, so leave BST alone), and the Gobbiebag quests (`bot_bags.cpp`) when the bag is short and fame allows.
- Crowding: 500 pool bots must not all stand at one mission NPC. Use the existing one-party-at-the-NPC queue (`JOB_MS_NOTES.md`), spread starts over time (a per-bot delay), and cap how many pool bots are on the same mission step at once.
- Remove the matching `not built yet` blocks from `bot_goals.cpp` for what this job builds.
- Log lines: `bots: <name> (pool) starts mission <id>`, `bots: <name> waits for <npc> (queue <n>)`.
- With the switch off, nothing changes.

Write `JOB_PE_NOTES.md` (file:line, log lines, how to test alone) and `JOB_PE_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Items, gil and travel come the way players get them: vendors, drops, NMs, quests, walking where the movement switches are on. No grants, no `addItem`, no silent teleports. No AH on Freetail.
