# Job PZ: polish from the sync11 soak: rods, Famiglia parties, BST charm (2026-11-28)

This worktree is `grok/job-sync` (3becf04). From the sync11 hour report on the test server (579 online, all features on):

1. **Fishing stops.** In the hour, fishing trips ended 11 times on 'party invite', 4 on 'rod broken' and once on 'stuck'. A broken rod should be replaced the player way (buy the same rod or the next one the bot can use, from a vendor) and the trip should continue or restart. Check that the 'party invite' stop is right: a real player's invite should win, and a bot's invite to a fishing bot that never joins parties (BST, citizen) shouldn't stop it.
2. **Famiglia (Windurst cohort, key_bot 3) barely parties:** 0 invites in the hour, against Keystone and Yamato forming parties. FP fixed the form-and-break loop. Now find why Famiglia leaders don't recruit at all (cohort recruit gates, WINDY_HOME, the meeting zone, level bands, the cohort's job mix, the backoff from FP held too long) and make them form parties like Keystone and Yamato.
3. **BST charm:** 4 landed and 7 failed (was 1 and 9). The failures were at high logged chances, for example 'Fatira charm failed on Phlebotomic Slug (90%)'. Check that the chance the bot logs uses the same CHR, level difference, gear and mob resist values as the server's roll at the moment Charm resolves (not when the target was picked), and whether the failed tries were refused before any roll (range, facing, line of sight, the target already engaged). Log the reason when the server refused rather than rolled.

Write `JOB_PZ_NOTES.md` (each item: cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Freetail takes server changes as modules only.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors. Keep it cheap per tick.
