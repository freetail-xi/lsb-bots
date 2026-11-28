# Job TK5 notes

The login ramp stacked one-off work on single ticks. A bot used to load its character, plan its gear, sort, wear, roll an activity, and get seeded into a party on the tick it logged in, and a grouping pass queried `bot_pool` once per unpartied bot. Those are spread now. The login rate is unchanged: still one bot per `LOGIN_INTERVAL`.

Times below are estimates from the ramp minutes in the job, not a traced sample. A logic tick is 400 ms, so a minute is about 150 ticks. The 995-online minute averaged prepare 6.6 ms, db 7.1 ms, upkeep 15.6 ms, body 72.3 ms, and its worst tick was 1017 ms. Steady ticks at that count are 138–153 ms average and 434–582 ms worst. The extra on the worst ramp tick is about 450–580 ms.

## Minute line

`TICK_PROFILE` still prints the old buckets. One more follows cohort:

`login {:.1f} ms ({:.1f} steps)`

`login` is first-login work only: the login call (character load, session row, catch-up), the first prepare, the first wear, and the first sort. A later prepare, sort, or wear stays in its own bucket. The count is how many of those steps ran per tick. Nested spans still count in both buckets, the way prepare counts inside upkeep. `login` also takes the cover, so it does not add to body. LoadChar was not in any bucket before this; it is in `login` now.

## One-off costs

### Character load — `bot_module.cpp:3681`

`enterZone` calls `charutils::LoadChar` (`charutils.cpp:830` in the server tree, which this job does not change). That is about fifteen statements plus the inventory query: chars, spells, profile, storage, look, jobs, exp, stats, recast, skills, unlocks, pet, flags, inventory, equipment, status effects. It has to stay one call per login. The server function loads one character, and the server sources are read only.

Estimate: 20–60 ms. It is the piece that still lands on the login tick. The ramp's average only rose about 15 ms over a steady minute, so it is not hundreds of ms, and it is not on every tick of that minute.

### Session row — `bot_module.cpp:3765`

A normal login deletes `accounts_sessions` for that char id and inserts one row. An arrival updates the row it already has. One round trip, about 1 ms. It stays per login: the row is what makes this process own the character.

### Diary — `bot_pool.cpp:1902` and the "logged in at" line in `bot_module.cpp`

`loadPool` already reads every diary in the one pool SELECT, and `loadDiary` copies that string. There is no per-login diary read. The first tick in a zone still writes one diary UPDATE for "logged in at". That is one write, about 1 ms, and it has to be saved.

### Catch-up — `bot_pool.cpp:2015`

Was `SELECT last_seen, play_style FROM bot_pool WHERE charid = ?` on every login, then sometimes an UPDATE of `play_style`, then `AddExperiencePoints` once per level owed, then another prepare. `refreshPoolRow` reads that bot's row once on login or arrival, and `catchUp` uses the refreshed row (`poolRowOf`). A restart of bots who were online within the hour grants nothing (`kAwayMin` is an hour). A long absence can grant several levels; that grant is still one bot per login tick, and the re-gear waits for the prepare budget instead of running inside `login`.

Estimate: about 1 ms for the SELECT. The grant, when it happens, is the exp calls, tens of ms if many levels are owed. That is rare on a restart.

### Job plan SQL — `bot_gear.cpp:790` `ensurePlan`

Was `SELECT subjob, start_job FROM bot_pool WHERE charid = ?` the first time a bot was reviewed. `formParties` calls `reviewJob` for every unpartied pool bot (`bot_module.cpp`, the side-0 review before a seed). During the ramp that is hundreds of bots on one tick, every 4 seconds, until each plan is cached on the bot. At about 1 ms a round trip, a few hundred unpartied bots is a few hundred ms. That grows with the online count, which matches the ramp: worst 498 at 439 online, worst 1017 at 995. The same columns are on the pool SELECT now. `ensurePlan` reads the map.

`subJobScript` (`bot_gear.cpp:576`) had its own `SELECT subjob` when `JOB_CHANGE` is off. It reads the same map. `loadCard` (`bot_goals.cpp:535`), `cardJobOf` (`bot_bst.cpp:948`), `personalityOf` (`bot_chat.cpp:917`), and `chattinessOf` (`bot_chat.cpp:986`) were the same shape, one row each, the first time goals or chat touched the bot. They read the map too. A character that was not in the load still queries.

### First prepare — `bot_gear.cpp:2185`, called from `bot_module.cpp:1748`

Gear plan, `learnSpells` (`bot_gear.cpp:436`), skill cap, and one Lua script. On a restart the spells are already learned, so `learnSpells` walks the spell list and does not write. The ramp's prepare average of 6.6 ms, with prepares landing on a fraction of the ticks, puts one prepare around 5–15 ms. A brand-new character writes one `SaveSpell` per new spell and is much slower; the budget below is what keeps a wave of those off one tick.

It used to run inside `enterZone` on the login tick (`bot_module.cpp` no longer calls it there), and `catchUp` called it again when levels were granted.

### First wear — `bot_gear.cpp:1913`, called from `bot_module.cpp:1820`

`PLAYER_ITEMS` sets `wearCheck` during the load. The old path wore on the login tick when `charId % 3 == 0`. A bag pass is a few ms, about 2–8 ms. It now runs on the same tick as that bot's first prepare, after the prepare, so the piece the plan just chose is what gets equipped.

### First sort — `bot_gear.cpp:2425`, called from `bot_module.cpp:1890`

The first pass scans the inventory and, when stacks can merge, does one bulk write. Later passes return at the stamp. A first pass is a few ms, and the write was already capped at 4 commits per tick. The login tick used to be one of them whenever `charId % 5 == 0`.

### Linkshell pearl — `bot_linkshell.cpp:334`, called from `bot_module.cpp:1907`

The first `linkshellUpkeep` builds a short Lua `addLinkpearl` for each shell the bot should wear. A few ms, about 2–10 ms. It is on the 2 second routine. The first slot used to be 0, which is the login tick. It is now slot `1 + charId % 5`, so 400–2000 ms after login.

### Cohort and Harem flags — `bot_pool.cpp:1491` and `bot_pool.cpp:1637`

These run once at startup, not on each login tick. If the roster is already flagged they return before any write. The first fill was one `UPDATE` per bot (`key_bot = 1` for Keystone, `key_bot = 4` for the Harem, and a job rewrite for a Harem card with no combat job). That is now one bulk rewrite and one bulk flag, inside a transaction. A fill of 25 Keystone bots was on the order of 25 round trips at startup, about 25 ms, and is one round trip now. The per-bot work those flags turn on (the pearl, the home walk) is the linkshell line above and the existing cohort bucket, one bot at a time.

### First activity roll — `bot_ai.cpp:7539`

`nextActivity` was unset until the first think, then `nameHash(name) % 180` seconds. A hash of 0 rolled on the login tick: weights, the roll, and often a camp or spot pick. One such roll is on the order of 10–40 ms when it picks a place (the activity average at 1,000 bots in the previous job was 6.5–11 ms, and that average hides the picks). The first roll now waits `2 + charId % 10` seconds (2 through 11). A zone-fill pass can log in several bots on one tick, and arrivals and citizens add more, so ten slots keep those rolls off the same tick.

### Recruit seeding — `bot_module.cpp:3007`

`formParties` still starts one party per side per 4 second pass. The cost that scaled with the ramp was the `reviewJob` / `ensurePlan` query on every unpartied pool bot in that pass, covered above. A bot is skipped until its first prepare and its login job review have both run, so the login tick does not also seed that bot. The next pass is at most 4 seconds after that, once the review has had a tick to land.

## Spread rule

The login tick does the character load, the session row, and catch-up. It does not prepare, sort, wear, review the job, hand a pearl, roll an activity, or seed a party.

- At most 2 first prepares per tick (`kLoginPrepareBudget`, `bot_module.cpp:185`), and none until 400 ms after that bot's login. The first wear is on that prepare's tick.
- At most 2 first sorts per tick (`kLoginSortBudget`), and none on the prepare's tick. Later sorts stay on the 2 second clock and are not counted against this.
- The first activity roll waits `2 + charId % 10` seconds (2 through 11). It does not run until the first prepare and the login job review have both run.
- The first routine (restock and the pearl) is 400–2000 ms after login, by `charId % 5`.
- A bot is not seeded, and does not start a party or a fight, until that prepare and review have run. A mob already targeting it is still fought.

Two prepares per 400 ms tick is 5 per second. A thousand first prepares finish in about 200 seconds, about 3.3 minutes. That is inside a ramp that already takes a few minutes, and it stays ahead of one login per tick. A longer `LOGIN_INTERVAL` finishes each bot's prepare on the tick after that bot, and does not stretch the ramp. The interval itself is not changed.

## Expected worst tick at 1,000 bots

A steady worst tick is 434–582 ms. A login tick adds one LoadChar, about 20–60 ms, and one pool-row refresh, and not the prepare, the sort, the wear, the activity roll, or a select per unpartied bot. A later tick adds at most two first prepares and their wears, about 2 × 10 ms, or at most two first sorts. The grouping pass no longer does a select per unpartied bot.

Those no longer pile onto the LoadChar tick, so the ramp's worst should fall from about 1017 ms to about 600–700 ms: a heavy steady tick plus one character load, and on other ticks a heavy steady tick plus two first prepares. The average should stay near the steady 138–153 ms, plus a few ms on the ticks that log someone in.

## Review fixes

- `bot_pool.cpp` catch-up: fixed. `refreshPoolRow` SELECTs that bot's pool row on each login and arrival, so `catchUp` sees the `last_seen` another map wrote.
- `bot_goals.cpp` stale pool columns: fixed. The same refresh replaces play style, personality, chattiness, subjob, and the card columns the other readers use.
- `bot_module.cpp` login HP: fixed. The login HP/MP fill runs again right after the first prepare, once the subjob and gear have raised the maximums.
- `bot_module.cpp` fight before prepare: fixed. `think` and `formParties` stay out of activities, parties, and fights until the first prepare and the login job review have run. A mob already targeting the bot is still fought.
- `bot_module.cpp` login job roll: fixed. The same gate keeps `think` from starting a trip or a party during the login hold, so the login roll is applied before play starts.
- `bot_ai.cpp` activity slots: fixed. The first roll waits `2 + charId % 10` seconds, and the comment no longer says logins are one per interval.
- `bot_pool.cpp` harem roles: fixed. A flag counts `keyRole(entry->job)` when the card is not rewritten, and the rewritten job when it is.
- `bot_pool.cpp` db timer: fixed. The key-bot and harem bulk transactions sit inside a `bots::BotDbTimer`.
- `bot_module.cpp` minute line: fixed. The profile line no longer prints a second `ms` after the login step count.
