# Job SP: a small purse for new players' gil (fresh start, Job J) (2026-11-27)

This worktree is `grok/job-sync` at sync8 (34074ec). Read `FS_DESIGN.md` (copied here), section 2 and section 4 "Job J", and build it:
- `bots.SMALL_PURSE` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`. With it on, `SHOP_GIL_RESERVE` is 0, and a purse under the old reserve (1000) may be spent whole on the most useful early buy (a weapon if the main hand is empty, then a Cure or the job's first spell scroll, then cheap armour), as the design says, so `SHOP_GIL_SHARE` doesn't make a 67 gil buy impossible from an 80 gil purse.
- Keep a small floor for consumables the bot needs to keep playing (for example bait for a fisher, or a few gil for a Home Point warp if `MOVE_WARPS` is on). Name the floor setting and give it a default.
- Log: `bots: <name> spends <gil> of <purse> on <item> (small purse)`.
- With the switch off, nothing changes.

Write `JOB_SP_NOTES.md` (file:line, log lines, how to test alone).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- No grants, no AH on Freetail.
