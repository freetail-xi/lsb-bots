# Job TK5: the login ramp spike (2026-11-28)

This worktree is sync13 (`e9a9c00`). On the test server with MAX_ONLINE 921 (1,000 online), steady ticks are 138–153 ms on average, worst 434–582. The worst ticks of the hour all come while bots are logging in after a restart (the ramp):
- 13:10, 995 online: avg 161.5, **worst 1017.2**. That window had upkeep 15.6, prepare 6.6, db 7.1, body 72.3, navq 4.3.
- Other ramp windows: worst 762.6 (682 online), 727.6 (865 online).
- Earlier ramps: 439 online had upkeep 11.3 and prepare 5.0 (worst 498); 839 online averaged 158 (worst 515).

So the ramp stacks several costs on single ticks: first-login prepare (gear plan, spells, skills, job plan SQL), first wear, first sort, login SQL (character load, pool rows, diary), linkshell pearl, cohort and Harem flags, `catchUp`, the first activity roll, and recruit seeding.

1. Trace the first ticks after a bot logs in (`bot_module.cpp` login and the first upkeep and think passes) and list each one-off cost.
2. Spread them out: a per-tick budget for first-login work (for example at most N first-login prepares and sorts per tick), a delay of a few seconds staggered by charId before a new bot's first activity roll, and batched login SQL where it's per-row today. Logins must not get slower overall: the bots should still be fully online within the same few minutes.
3. Add a `login` bucket to the minute line (first-login work in ms and count).
4. Write `JOB_TK5_NOTES.md`: each one-off cost (file:line, ms per login), the spread rule, and the expected worst tick at 1,000 bots.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.**
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
- Name local positions `standAt`, never `stand` (that shadows `bots::stand`). Never keep a `const char*` into a `std::string` that can be freed, or an entity pointer across ticks.
