# Job WS: keepWoundsStatus writes the quest list on every pass (2026-11-28)

This worktree is `grok/job-sync` (sync16 plus the guide). Job PR added `keepWoundsStatus` (`bot_mission.cpp`), which restores the Chocobo's Wounds quest bit when `Quest[3][4]Prog` is set but the bit is clear. The test-server operator noticed that it rate-limits only its log line. If the bit keeps dropping, `charutils::SaveQuestsList` still runs on every `jobUnlock` pass, which is a database write per bot per pass, and the comment says that's prevented.

Fix:
1. Restore the bit at most once per bot per hour (or once per login) and log once. If the bit is clear again after a restore, stop restoring for that bot, log `bots: <name> chocobo's wounds bit keeps dropping (Prog <n>)` once, and give up the licence trip for the hop window.
2. Find why the bit could drop after the quest has been accepted (a later save from another path, `addQuest`/`delQuest`, a quest log reload). If the cause is in the bot module, fix it there. If it's server-side, say so in the notes.
3. Make the comment match the code.

Write `JOB_WS_NOTES.md`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Compare a `std::optional` with `has_value()`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
