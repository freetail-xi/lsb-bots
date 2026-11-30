# Job SG notes: the Sages, and the players' linkshell

Three settings, all off or unset by default: `SAGE_BOTS` (false), `SAGE_BOTS_ONLINE` (5, clamped 4 to 6), and `PLAYER_LS_NAME` ('Waypoint'). They live in `bots.h:1226` and onward, and are documented at `settings/bots.lua.example:256` and `BOTS_GUIDE.md:86` ("The Sages"). The server module has its own switch, `PLAYER_LS`, which is false by default. It is the module's local setting, and `bots.PLAYER_LS` turns it on too (`settings/bots.lua.example:259`). With `SAGE_BOTS` false the bot module reads no `sage` column, flags no row, opens no shell, and answers nothing. Every hook checks `sageBotsOn()` or `sageBot(bot)` first.

## Part A: the players' linkshell (server side, for the manager to move)

- **One-time SQL:** `server/db-fixes/2026-11-29_player_linkshell.sql`. It runs `INSERT ... SELECT ... WHERE NOT EXISTS` on `linkshells` (name 'Waypoint', color 0xF0F8, postrights 1), so it is safe to re-run. Move it to `freetail/db-fixes/`. If `PLAYER_LS_NAME` changes, the name in the SQL has to change with it.
- **The module:** `server/modules/custom/lua/player_linkshell.lua`. Move it to `modules/custom/lua/` and add `custom/lua/player_linkshell.lua` to `modules/init.txt`.
  - It overrides `xi.player.onGameIn`. On a login (not a zone change) it waits 3 seconds, the way `announce_player_login.lua` does, then gives the pearl if the player holds none of that shell. A new character's first login is its creation: LSB calls `charCreate` from inside `onGameIn` when `firstLogin` is set, so one override covers both cases.
  - Pool bots are skipped through `BotsIsPoolChar(charId)`, a Lua function the bot module registers in `OnInit` (`bot_module.cpp:1080`). If the bot module is not loaded, the function does not exist and everyone counts as real. Sages wear the pearl through the bot module instead (part B).
  - A full inventory logs a line and waits for the next login. A pearl already in linkshell slot 2 stays where it is: the new pearl is equipped only when slot 2 is empty.
- **LSB API used:**
  - `CLuaBaseEntity:addLinkpearl(lsname, equip)` (`src/map/lua/lua_base_entity.cpp:5251`). It reads `linkshells` by name, spawns item 515 (a linkpearl; 514, a pearlsack, for a GM), signs it, gives it through `ItemClaimTransaction`, and with `equip` runs `linkshell::AddOnlineMember` and binds it to `SLOT_LINK2`.
  - `findItems(itemId)` over all containers, `CLuaItem:getSignature()` (for a linkshell item this decodes the shell name, `item_linkshell.cpp:69`), `getEquippedItem(xi.slot.LINK2)` and `getFreeSlotsCount()`.
  - The bot side uses the same `addLinkpearl`, through its usual Lua script, plus `linkshell::AddOnlineMember` and `bindEquip` (`equipPearl` in `bot_linkshell.cpp`). If the SQL has not run, `openShell` falls back to `linkshell::RegisterNewLinkshell`.
- **Checks:** `luajit -b` parses the module cleanly. LSB's own Lua checks (`tools/ci/sanity_checks.sh`) were not run, because they belong to the server tree.

## Part B: the Sages (bot module)

### Who they are
- `flagSages` is at `bot_sage.cpp:301`. It is called from `OnInit` before Harem and Keystone (`bot_module.cpp:1022`).
  - It adds `bot_pool.sage` (`ALTER TABLE ... ADD COLUMN IF NOT EXISTS`) only while the switch is on.
  - It reads the flags, then fills up to `SAGE_BOTS_ONLINE` from `key_bot = 0` rows that are not citizens and whose card (`card_job`, or `job`) is a helper job: WHM, RDM, THF, PLD, BRD or NIN (`bot_sage.cpp:44`). The card level, or the pool level, must be 75 or more.
  - It takes jobs round-robin for variety, in name order, and writes one bulk `UPDATE ... WHERE key_bot = 0`. It never clears a flag.
- A Sage stays a cohort-0 pool bot, so it is still "side 0" everywhere else. `flagKeyBots` and `flagHarem` skip Sage rows (`bot_pool.cpp:1559`, `bot_pool.cpp:1726`).
- **Fresh start:** there is no exemption. The card is what is checked, not the live level, so a wiped Sage is still picked. It levels as a pool bot.
  - Below the request's level (the player's level, and the NM's minimum level) it says "I'm only level N, too low to help with that yet. ask me anything though", once per player and line every 30 minutes. It still answers questions.

### Always online, spread out
- In the census loop, Sage rows are counted apart from `plain`. Sages online are added to `sideTarget_[0]`, so they sit beside `MAX_ONLINE` and no pool bot is dropped for them (`bot_module.cpp:1357`, `bot_module.cpp:1418`).
- One Sage logs in per `LOGIN_INTERVAL` until `min(SAGE_BOTS_ONLINE, rows)` are on (`bot_module.cpp:1509`, `loginSage` at `bot_module.cpp:2527`).
  - On a split, only the map that serves Lower Jeuno logs Sages in.
  - `loginNext` skips Sage rows. The over-cap drop, the session clock and `rotate` all leave Sages alone. The empty-server drain still logs them out.
- `placeAndLogin` (`bot_module.cpp:2323`) places a level-75 Sage through `sageLoginPlace` (`bot_sage.cpp:438`). The choice is the city zone with the fewest Sages, from Lower Jeuno, Bastok Markets, Southern San d'Oria, Windurst Woods, Upper Jeuno and Ru'Lude, at a `homeSpot`. This is the same login `placeAt` the cohorts and camps already use. A Sage under 75 takes the ordinary login.
- **The pearl:** `linkshellUpkeep` (`bot_linkshell.cpp:388`) gives a Sage the `PLAYER_LS_NAME` pearl, in slot 1 when that is free, otherwise slot 2. Sages are left out of Wanderers. `playerShellKind` (`bot_linkshell.cpp:302`) reports which slot holds the shell.

### What they answer (`noteSageChat`, `bot_sage.cpp:479`)
- **The hook:** one call at the top of `handleChat`, before `noteHuntChat` (`bot_chat.cpp:1940`), so it runs with chat off.
- **What it reads:** each shell line heard by the Sages (grouped, so it is handled once), tells to a Sage, and a say or party line only when it is a thanks.
- **Help requests:** a line is a request when it matches HH's phrases (`huntAsk`), or "help camp", "help me camp", "help me with", "help me get", or an escort phrase.
  - An escort, a mission ("mission", "rank", or a nation followed by a number, so "bastok 23" after the fold) or a quest is a *follow* help.
  - Anything else goes through HH's `parseTarget`, with the Harem NM table, "this nm" and the speaker's target. A request whose NM is not found is also a follow help.
- **`sageOffer`** (`bot_hunthelp.cpp:1099`) picks up to two Sages.
  - A Sage is free when it is alive, not zoning, not in an event, battlefield, mission or hourglass trip, not in a real player's party, not fighting, and at or above the needed level. Free Sages in the player's zone come first, then the target's zone, then higher level.
  - It makes ordinary HH `Help` rows with `sage = true` and `until = 2h`. The lead answers on the channel that asked: "I can help with Leaping Lizzy, inviting you", or "on my way".
  - If nobody is free, one Sage says "all busy right now, try again in a bit", once per player and line every 30 minutes. A player who already has helpers gets no second answer.
- **HH's flow then runs as it is.** `huntHelpSteer` handles the invite, leaving a bot party, the walk with `routeToZone` and `walkTo`, the camp `survey`, the drops passed by `passHuntLoot`, thanks, leaving the party and the time limit.
  - Changes inside HH: `helpOn(help)` (`bot_hunthelp.cpp:103`) lets a Sage row run under `SAGE_BOTS` whatever `HUNT_HELP` says.
  - `huntHelpActive` (`bot_hunthelp.cpp:1402`) uses `helpOn` too.
  - Follow rows branch to `followHelp` (`bot_hunthelp.cpp:1019`, called at `bot_hunthelp.cpp:1541`). Out of the player's zone it uses `routeToZone` to the player's zone. In the zone it uses `walkTo` toward the player. While the player is engaged it sets `focusTarget` on the player's mob, unless another real player is camping it. A Sage never talks to an NPC or trades for the player.
- **Thanks:** HH's thanks block is now `thankHelpers` (`bot_hunthelp.cpp:1220`), shared by both callers. The lead says goodbye and leaves only its own party slot.
- **Questions:**
  - A line counts as a question when it starts with where, how, what, which, when or "anyone know", or has a `?` together with where, "how do" or "what level". Small talk ("how are you") is left out.
  - Answers come from `answerFor` (`bot_sage.cpp:216`):
    - chocobo stables and the license (`kStables` in `bot_route.cpp`, plus Brutus's quest on bg-wiki)
    - the subjob quests (`bots::sq` in `bot_job_data.h`)
    - the airship pass (bg-wiki: mission 4-1 and Kam'lanaut, or 500,000 gil from Derrick)
    - "where do I level at N", through `campZoneNames(N, 3)`
  - Anything else gets "not sure, try bg-wiki". One Sage answers, taking turns, and the same question from the same player is answered once every 2 minutes.
- **Lines taken off `bot.heard`:** everything handled, and every other shell line, so no persona chatter. A tell that is not handled stays for ordinary chat.

## Test

The in-client test was not run. The plan is `JOB_SG_TEST.json` (format from `vana-tester/JOB_VT.md` §3; `server_log_cmd` is left for the manager).

1. Set `SAGE_BOTS = true` and `PLAYER_LS = true`, run the SQL, and list the module.
2. A new real character logs in: `[player_linkshell] Name gets a Waypoint pearl`, and the pearl is in slot 2.
3. The log shows `bots: linkshell Waypoint is id N` and `bots: sage X logs in at Lower Jeuno` (and other cities).
4. In the shell, "can someone help me camp Leaping Lizzy" gets one line, "I can help with Leaping Lizzy, inviting you" (`bots: sage X helps Name with Leaping Lizzy`).
5. The invite arrives. The Sage walks to South Gustaberg and the Rock Lizard placeholders nearest the player, and fights them once the player is in the party and within 40 yalms.
6. "/p thanks" gets `bots: X stops helping Name (thanks)`.

## Not done, or not verified

- **Nothing ran in game:** not the login pearl, not the shell replies, not a walk.
- **TOWN_LIFE** is not in this tree, so there are no moods. A level-75 Sage starts in a city, but after that it plays like any pool bot (camps, crafts and so on), and it is not walked back to town. It answers the shell from anywhere.
- **Quest help:** "point at the NPC" is not done. The bot has no quest-to-NPC table for arbitrary quests. A quest or mission help is a party plus a walk with the player.
- **Mission flag:** a Sage on its own mission trip (`bot.mission`) is not counted free, which is HH's rule.
- **Split mode:** only the Lower Jeuno map logs Sages in. A Sage handed off to another map is not counted there, so the Jeuno map can top up past five. A cross-map count like `cohortSessionCount` is not done.
- **The answer table** is small on purpose (four facts). Mission and quest data could feed more later.
- **Settings reload:** turning `SAGE_BOTS` on with a reload, not a restart, flags nobody until the next start.
- **New-player pearl:** the `addLinkpearl` equip goes to slot 2 even for a brand-new character, whose slot 1 is empty. That is LSB's behaviour.

## Self-review

Two passes over `git diff` and `bot_sage.cpp`:

- **Tells to a Sage:** HH's `noteHuntChat` would have taken a help tell to a Sage and answered "sorry, no one around", because Sages are not hunt members. `noteSageChat` now runs first and takes those lines.
- **`HUNT_HELP` off:** `huntHelpSteer` ended every row when `HUNT_HELP` was off, so Sage help would have needed `HUNT_HELP`. Rows now carry `sage`, and `helpOn` decides.
- **The thanks rule** was muddled in the first draft and took any tell. Now a thanks is taken only when it actually dismissed helpers, or when it was said in the shell.
- **Retarget:** HH's NM retarget would have left `follow` set. It now clears it and keeps the 2-hour limit for a Sage.
- **Split mode:** every map process would have logged in its own five Sages. Now only the Lower Jeuno map does.
- **Word matches:** "lv", "xp", "exp" and "sj" were substring matches ("elvaan"). They are whole words now.
- **The build:** `grok-job build` gave BUILD OK, 28 bot objects (`/home/cocien/src/grok-logs/build-lsb-bots-job-sg.log`), after both passes. The first attempt was cut off while it waited for the lock.
