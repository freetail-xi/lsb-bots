# Job SG: the Sages, mentor bots in the players' linkshell (2026-11-28)

The owner: **"I would also like a few bots that will stay in the players LS (we'll make a placeholder LS on test that every player starts with) that are sages and will also help with quests and nm camps if asked."**

**Build on job HH** (`JOB_HH_NOTES.md`): its help-request parser and the helper flow (party up, walk there, camp the PHs, pass the drops). This job starts after HH is merged into this worktree's base. Read HH's notes first and reuse its functions; don't write a second parser.

## Part A: the players' linkshell (server side, test server only)
- **The shell:** a placeholder linkshell, name from the setting `PLAYER_LS_NAME` (default `'Waypoint'`; letters only). It's created once, by a one-time SQL in `freetail/db-fixes/` (test only, dated name, safe to re-run: create only if missing). Write it as a file in this worktree under `server/db-fixes/`; the manager moves it to the server branch.
- **The pearl:** every real player gets a pearl. A new character gets one at creation, and an existing real player gets one at next login if they have none. This must be a Freetail module, not a core edit: a Lua module (`modules/custom/lua/`, listed in `init.txt`) using LSB's own linkshell and pearl functions. Write it under `server/modules/` here; the manager moves it to the server branch.
  - Bots never get this pearl, except the Sages.
  - The module is off unless `PLAYER_LS` is set (a module setting, default off). It's test server only for now.
  - Check LSB's current API for making a pearl and linking it to a shell, and say what you used.

## Part B: the Sages (bot module)
- **Who:** a new small group, `SAGE_BOTS` (default false), with `SAGE_BOTS_ONLINE` 4–6 (default 5), always online, flagged from existing pool rows of level 75.
  - Varied jobs that help low players: WHM, RDM, PLD, BRD, NIN, THF, or similar.
  - **The fresh start wipes them too** (owner, 2026-11-28): no exemption. Under FRESH_START they start at level 1 like every bot and level the player way toward their card. Until a Sage is high enough to help with a request (at or above the player's level, or the NM's), it answers questions and says it's too low to help; at 75 it's a full helper. Pick Sage rows whose cards are helper jobs at 75.
  - They wear the `PLAYER_LS_NAME` pearl, plus no other group's.
- **Where they are:** in the cities and Jeuno doing ordinary things (TOWN_LIFE moods if on), spread out, never all in one zone.
- **What they answer**, in the players' LS (and tells):
  1. **Help requests, through HH's flow:** "can someone help me with the Ruby quest?", "help camp Leaping Lizzy", "need help with Bastok 2-3", "escort me to Jeuno". One or two Sages who are free say they'll come, party up, travel there the player way (no teleports), and help:
     - **Quests:** walk with them, fight what the quest needs, point at the NPC. Never do the quest for them, and never trade them quest items.
     - **NM camps:** HH's camp flow; the player gets the drop.
     - **Escorts:** walk with them.
  2. **Plain game questions**, in short factual answers: "where's the chocobo stable", "how do I get my subjob", "where do I level at 12". Use the bot's own knowledge tables where they exist (camps, the PB gathering spots, quest and mission data, NPC positions). If a question isn't covered, say "not sure, try bg-wiki". No chatty persona lines: personalities are on the back burner. One Sage answers, not all five.
  3. **When none is free**, one says so once ("all busy right now, try again in a bit").
- **Rules:** real players first; at most two Sages on one player's request; a Sage leaves politely when the player says thanks or done, or after 2 hours; no grants of any kind.

Settings: `SAGE_BOTS`, `SAGE_BOTS_ONLINE`, `PLAYER_LS_NAME`, all documented in `settings/bots.lua.example` and `BOTS_GUIDE.md`.

Don't touch the running jobs' areas: PB2, HP, PF, NJ, ES, TL, LC, OP, WF. Keep hooks small and note them.

Write `JOB_SG_NOTES.md`: parts A and B with `file:line`, the LSB linkshell API used, the one-time SQL, the settings, and a test (a new real character logs in with the Waypoint pearl; in LS, "can someone help me camp Leaping Lizzy" gets one Sage who parties, walks to the Lizzy PHs and fights them with the player).
House rules apply: `build_worktree` until BUILD OK (the bot module part), `luac -p` or LSB's Lua check for the server module, then both self-reviews.
