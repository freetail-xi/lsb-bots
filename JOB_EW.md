# Job EW: cohort endgame stays asleep until enough members are high enough level (fresh start, Job I) (2026-11-27)

This worktree is `grok/job-sync` at sync8 (34074ec). The cohorts are Keystone (key_bot 1), Yamato (2), Famiglia (3) and Vanadiel's Harem (4, `bot_harem.cpp`). Read `FS_DESIGN.md` (copied here), section 6 and section 4 "Job I", and build it:
- `bots.ENDGAME_WAKE` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`. The existing duty switches (`DYNAMIS`, `SKY`, `SEA`, `DYNA_HOURGLASS`, `KEY_ALLIANCE`, `HAREM_NM` HNM/King hunts) stay the master off switches.
- Each endgame duty gains one condition: at least six members of that cohort at the duty's level, counted from the live character levels (`char_stats`/`char_jobs`), not the card. Below that, the cohort plays normally (levels, quests, missions, partying), and the duty logs once: `bots: <cohort> <duty> asleep (<n>/6 at <level>)`. When it wakes, log `bots: <cohort> <duty> wakes`.
- Only members at the level take part. Lower members aren't pulled into an endgame zone.
- Guard the risk in the design: a `KEY_BOTS_POOL` fill after a reset must not steal key flags from the SQL's rows or add pool bots to a cohort.
- With the switch off, nothing changes.

Write `JOB_EW_NOTES.md` (file:line, log lines, how to test alone) and `JOB_EW_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Items, gil and travel come the way players get them: vendors, drops, NMs, quests, walking where the movement switches are on. No grants, no `addItem`, no silent teleports. No AH on Freetail.
