# Job LB: limit breaks and Maat (fresh start, Job E) (2026-11-27)

This worktree is `grok/job-sync` (sync8 in progress: FRESH_START, the GB goal planner in `bot_goals.cpp`, the mission runner with job unlocks and BQ). Read `FS_DESIGN.md` (copied here), section 3 steps 6–11 and section 4 "Job E", and build Job E:
- `bots.LIMIT_BREAKS` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`.
- Mission-runner rows for LB1–LB4 (Maat's quests in Ru'Lude Gardens: the item fetches, trades and fights the server scripts in `/home/cocien/src/server-grokbuild/scripts/quests/jeuno/LB0*.lua` need; follow them exactly) and LB5 Shattering Stars (the Maat battlefield, reusing the BCNM runner). The server cap is 75: don't build LB6+.
- The checks the scripts make (LB1: level exactly 50 and cap 50; Maat: main job 1–15, level >= 66, cap exactly 70). The planner must stop levelling at the cap and do the break. Wire the breaks into `bot_goals.cpp` so those goals are no longer `not built yet`, and so the planner levels the card's other job while a break is blocked (party fight, a missing item).
- The fights that need a party wait for one (cohort or formed party, or a real player in the party). Nothing grants a win.
- Log lines: `bots: <name> starts limit break <n>`, `bots: <name> limit break <n> done (cap <c>)`, `bots: <name> limit break <n> blocked (<reason>)`.
- With the switch off, nothing changes.

Write `JOB_LB_NOTES.md` (file:line, log lines, how to test alone) and `JOB_LB_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Items, gil and travel come the way players get them: vendors, drops, NMs, quests, walking where the movement switches are on. No grants, no `addItem`, no silent teleports. No AH on Freetail.
