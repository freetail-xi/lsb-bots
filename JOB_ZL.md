# Job ZL: remaining zone loops and the missing Yamato pearl (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail). Read `JOB_MX_NOTES.md` (the one-movement-owner fix and the zone-loop guard), `JOB_KB_NOTES.md` / `JOB_JP_NOTES.md` (cohorts, linkshells) and `JOB_MV1_NOTES.md` / `JOB_MV2_NOTES.md`.

## Live results (test server, build d816675, 10:38–10:49; MISSIONS, KEY_BOTS, JP_BOTS, ALLIANCE, KEY_ALLIANCE on; MOVE_MISSIONS off)
- Duplicate party rows and bad positions are gone, and the JP hand-off works.
- **The zone-loop guard still fired twice**:
  - 10:40:16 `Godfrey zone loop (Metalworks, Bastok Mines, Metalworks, The Shrine Of Ru'Avitau, Aydeewa Subterrane)`
  - 10:40:19 `Fenuvi zone loop (The Shrine Of Ru'Avitau, Aydeewa Subterrane, Windurst Woods, Port Windurst, Inner Horutoto Ruins)`
  Both jump to Ru'Avitau/Aydeewa mid-mission-route, which looks like a party camp or party follow (the party is at a level-75 camp there) still pulling a bot that is on a mission trip. MX's single movement owner doesn't cover every path. Find every remaining caller of an instant zone move that can run for a bot with an active mission trip (`follow`, camp head-out, the party gather, KA/AL alliance follow, `returnUntil`, rescue, logout paths) and make the mission trip the only owner while it runs. Or, if the bot is in a party, either the mission trip waits until the party is idle in a city, or the bot leaves the party (with a log line) before starting the trip. Pick the simplest rule that avoids loops, say which one in the notes, and log `bots: <name> mission trip paused/started (<reason>)`.
- **One JP bot doesn't wear the Yamato pearl** (`jp bots: 18/18 online, yamato 17 wearing`). Find why a cohort bot can miss its pearl (a full inventory, the equip failing after a zone change, the linkshell handout racing the login) and make the census retry the handout for any online JP/Keystone bot that isn't wearing its pearl, once per census, with a log line.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- No behaviour change with the switches off. Bots act only through client packets. Keep tick cost low.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_ZL_NOTES.md` (root causes with `file:line`, the rule chosen, line numbers changed).
