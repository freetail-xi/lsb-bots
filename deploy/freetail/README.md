# Deploying sync41.5.32 on Freetail the way the test server ran it

These files reproduce the test server's setup for this PR: fresh start (every bot begins again at level 1 and levels
the player way), the party and camp rules, activities, cohorts, and the Sages with the players' Waypoint linkshell.

Nothing in this folder runs by itself. dbtool imports every `*.sql` under the module, and the server loads every `*.lua` under a module, so
the SQL and Lua files here end in `.txt`. They run only when you run or copy them by hand (`SOURCE` takes any file name).

| File | What it is | Where it goes |
|---|---|---|
| `bots.lua.freetail` | The test server's `settings/bots.lua`, adjusted for Freetail (see below) | Your `settings/bots.lua`, keeping your own `LLM_*` and `PANEL_GM_ACCOUNTS` values |
| `2026-11-27_bots_check_fresh_start.sql.txt` | Read-only dry run: lists who the reset would change and who it keeps | Run by hand, before and after the reset |
| `2026-11-27_bots_fresh_start_reset.sql.txt` | The bot wipe. Bots only; citizens and real players are kept. Copies the old bot rows into `bot_fs_backup_*` first | Run by hand, once, with the map stopped |
| `2026-11-29_player_linkshell.sql.txt` | Creates the Waypoint linkshell row once (safe to re-run) | Run by hand once, or add to your db-fixes |
| `player_linkshell.lua.txt` | Gives every real player a Waypoint pearl at login (never equipped automatically). Off unless `PLAYER_LS = true` | Copy as `modules/custom/lua/player_linkshell.lua`, plus the line `custom/lua/player_linkshell.lua` in `modules/init.txt` |

sha256 (the same files the test server ran):
- check `cb17e3c1a84914e38895a82a7a498c338a4a023d5cc6090a46730477df5a08bc`
- reset `3d59c312a8db5f4352727975f5050191b83e8f697f1aa63d6ce09365cd3a5751`
- linkshell SQL `8b654d5f994f91d2c9f587bf4125c97700987bde68e4cb389e270c3d5fca4198`
- player_linkshell.lua `0b19293cd1d8c3cf97db9b12c1b600c478ba52355dd46508ac5470928bd0a27a`

## Steps, in order

1. Merge this PR into your `modules/bots` and rebuild `xi_map`. Don't start the new map yet.
2. Run the dry run and keep its output:
   `mysql -u <user> -p xidb -e "SET @fs_citizens := 30; SOURCE /path/to/2026-11-27_bots_check_fresh_start.sql.txt;"`
3. Take a full backup:
   `mysqldump -u <user> -p --single-transaction --routines xidb > fresh-start-backup-$(date +%F).sql`
   Also keep a copy of your current `settings/bots.lua`.
4. Stop the map server, and make sure `xi_map` has exited.
5. Run the wipe:
   `mysql -u <user> -p xidb -e "SET @fs_apply := 1; SET @fs_citizens := 30; SOURCE /path/to/2026-11-27_bots_fresh_start_reset.sql.txt;"`
   `@fs_citizens` must equal `CITIZENS` in bots.lua (30 here). Those lowest bot ids stay as town citizens.
6. Run the dry run again and compare: pool bots now at level 1, citizens unchanged.
7. Run `2026-11-29_player_linkshell.sql.txt` once, copy `player_linkshell.lua.txt` to `modules/custom/lua/player_linkshell.lua`, and add its
   line to `modules/init.txt`.
8. In `settings/map.lua`, set `FISHING_ENABLE = true`. Bots fish, and the test server had it on.
9. Put `bots.lua.freetail` in place as `settings/bots.lua`, with your own `LLM_URL`, `LLM_API_KEY`, `LLM_MODEL` and
   `PANEL_GM_ACCOUNTS`. If you don't run a chat model, set `CHAT_ENABLED` and `LLM_ORDERS` to false.
10. Start the map. Search the map log for `bots:`. A healthy start is described in BOTS_GUIDE.md under "How to check
    it is working".

To undo: stop the map, restore the backup from step 3, and put the old `bots.lua` back.

## Differences from the test server

- `ACTIVE_EVERYWHERE = false` and `KEEP_ONLINE = false`: bots act only where real players are, and log out after the
  last one leaves (Freetail's "real players first" rule). Test had both true.
- `ORB_PILOT = false`: test used a local model for piloted bots.
- `TICK_PROFILE = false` and no `FISH_DEBUG`: log noise only.
- `MAX_ONLINE = 700`, as tested. The test server also skipped a per-bot save on the in-game day change, in a core edit
  that is NOT part of this PR. Without it, watch the tick line around the Vana'diel day change. If `xi_map` gets
  close to the 2-second watchdog, lower `MAX_ONLINE` (400 is a safe start).
- `AH_ENABLED = false` (Freetail rule), the same as test.
