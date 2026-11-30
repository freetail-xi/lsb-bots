# Job LC: level caps past 75, behind switches (2026-11-28)

This worktree is `grok/job-sync`. Today the bot side stops at 75: the card is `LEAST(level, 75)`, the goal planner caps its ladder at 75, and the limit-break runner (Job LB) builds LB1–LB5 (Maat) only, with no LB6+ (`bots.h`, `bot_goals.cpp`, `JOB_LB_NOTES.md`, `FS_DESIGN.md` section 3). The owner hasn't decided Freetail's cap, but wants it switchable: "bots stop at 75, but I'd like a switch to let them go to 99 if we decide to implement it, or switches for each level cap retail introduced after 75."

Build (everything defaults to today's behaviour: cap 75):
1. **`bots.LEVEL_CAP`** (default 75) in `settings/bots.lua.example`. Allowed values are the retail steps 75, 80, 85, 90, 95 and 99; round anything else down to a step and log it once. It is the highest level a bot works toward. It never exceeds the server's own `main.MAX_LEVEL` (read it, and log when the bot cap is clipped).
2. **Limit breaks 6–10** in the mission runner, following the server's scripts exactly (`/home/cocien/src/server-grokbuild/scripts/quests/jeuno/LB06…LB10`, and anything they need, such as Beyond Infinity and its fight). Each break runs only when `LEVEL_CAP` is above the cap it lifts. Needs `LIMIT_BREAKS`. Party fights wait for a party, as LB1–LB5 do. No grants.
3. **Goal planner:** the ladder continues past 75 up to `LEVEL_CAP`, with the genkai gates at 75/80/85/90/95. A new **`bots.CARD_BEYOND`** (default false): once a bot finishes its card (for example 75 DRK / 37 SAM), it keeps levelling its home job toward `LEVEL_CAP`. If false, a bot stops at its card as today.
4. **The card:** `card_level` is stored as `LEAST(level, 75)` today. Leave the stored value alone; the planner reads the cap at run time.
5. Make sure nothing else in the module assumes 75 (search for 75 and `kEndgameLevel`, which is used by endgame wake). Note each one, and change only what must follow `LEVEL_CAP`. Endgame duties at 75 stay at 75.
6. Log: `bots: <name> level cap <n> (server MAX_LEVEL <m>)` once at start, and the LB6–10 lines in the same shape as LB1–5.

Write `JOB_LC_NOTES.md` (file:line, log lines, how to test one bot at a time) and `JOB_LC_TEST.json`.

## Rules
- The house rules in `.cursor/rules/grok-house.mdc` apply. Compile with the `build_worktree` tool and run the self-review before you finish.
- Work only in this worktree.
