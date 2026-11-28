# Job FP: Famiglia parties that break at once, and bad pos_y saves (2026-11-27)

This worktree is `grok/job-sync` (dec0a16), the build now on the test server (sync7). The test-server hour report (19:12–20:12) found:

1. **Famiglia parties form and break within a second.** There were 512 party log lines from the 18 Famiglia bots (`key_bot = 3`), almost all invites. Only 3 were `Added <fam> to … party`, and 4 were `left the party`. For example, Sasanopo invites Bitugatu, adds them, then leaves 0.4 s later. Keystone (`key_bot = 1`) and Yamato (`key_bot = 2`) parties hold. Find why a cohort-3 leader (or member) leaves right after adding. Check everything that compares or branches on `key_bot` / the cohort: party builder V and `formParties`, the cohort linkshell and leader picks, the `left the party` path (`bot_ai.cpp:361`), the zone-loop and party-drop rules, and any table that lists cohorts 1 and 2 but not 3. Fix it so Famiglia parties form and hold like Keystone and Yamato parties. Also look at the invite spam: 500+ invites in an hour from 18 bots is too many, so add a backoff if one is missing.
2. **`Query Failed … UPDATE chars SET pos_zone/pos_x/pos_y … Out of range value for column 'pos_y'`** happened 4 times in an hour. A bot position with a NaN, infinite or huge y is being saved. Save sites include `bot_world.cpp:356` and `:404`, `bot_module.cpp:2453`, `:2456` and `:2563`. Find where the bad y comes from (a navmesh miss, a divide, an unset spot) and fix the source. Also add a guard at the save sites: when a value isn't finite or is out of range, don't write it, and log `bots: <name> bad position <x> <y> <z> in <zone> from <caller>` once per bot per hour. Note that another job (SA) already clamps bad positions in its own tree, so keep this change small and local.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Write `JOB_FP_NOTES.md`: the cause of each problem (file:line), what you changed, and the log lines to watch on the test server.
