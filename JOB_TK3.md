# Job TK3: the 'body' and 'mob' tick buckets (2026-11-28)

This worktree is sync11 (`269b675`). On the test server (sync10, about 579 bots online, TICK_PROFILE on) the steady tick was about 235 ms: prepare ~100 (fixed in sync11 by WD), wear ~32, **body ~44**, **mob ~24**, gear ~35 (double-counted with wear, fixed in sync11). Once WD lands, body and mob are the biggest. 'body' is think time no other span took; 'mob' is the mob walks.

1. Split 'body' into sub-spans for the big blocks of `think` (`bot_ai.cpp`): packet reading, party and leader logic, activity choice, combat setup, the idle checks, chat, and the cohort and Harem blocks. Then find the per-bot per-tick work there and make it cheap: throttle, cache per zone per tick, early return. Same rule as TK and TK2: no change a player can see except timing of a second or two.
2. 'mob': find every per-bot walk over the zone's mobs (`ForEachMob`, `profiledMobs`, the target and aggro scans) that the once-per-zone snapshot could serve instead, and move them onto it.
3. Write `JOB_TK3_NOTES.md`: each cost (file:line, estimated ms at 579 bots), the fix, and the new buckets.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree (`/home/cocien/src/server-grokbuild`) are read only.** Never edit them. If a fix needs a core server change, write it as `SERVER_PATCH.diff` in this worktree and say so in the notes.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors.
