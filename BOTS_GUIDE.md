# Bots guide

For the people who run Freetail. The bots are extra characters on the same server as you. This is what the switches do, what you should see in the log when they are healthy, and what to turn off when they are not.

The list of switches, with these defaults, is `settings/bots.lua.example` in the bots module. The server reads its own `bots.lua`, kept with the other server settings, not inside the module. Copy the example once, edit the copy, and restart the map. Keep that live file private. It can hold a chat key.

New features ship off. A switch that is off leaves the bots exactly as they were before that feature existed, so turn them on one at a time and watch the log after each.

A blank cell under **Fresh start** means `FRESH_START` leaves your value alone. **Forced on** or **forced off** means that master switch wins, whatever you typed.

## What the bots are

Each bot is an ordinary character with a session that never goes out to a real client. The server handles their packets the same way it handles yours, so the rest of the world treats them as players. They log in, take invites, follow, fight, heal, form their own parties, and can chat.

They come from the `bot_pool` table, which the module creates the first time it starts. A row that does not have a character yet gets an account and a character on the next start. Those accounts are for bots. A person does not log into them.

In game, `!bots` lists who is online, `!bot Name` shows one bot and why it is doing what it is doing, and `!rotatebots` swaps bots who are not in a party.

### House rules

Four rules for Freetail. The switches that carry them out are marked in the tables.

- **Real players first.** While people are on, bots play in zones where a real player is. Elsewhere they stand idle. They leave a real player's claimed mobs alone, and they still fight back if something hits them. After the last real player leaves, they log out. Do not turn on the test switches that keep them hunting in empty zones or logged in overnight.
- **No grants.** Gear, spells, job unlocks, inventory size, and experience are not handed to them. They earn those the way a player does. `FRESH_START` is the switch that forces this, after a character wipe you run by hand with the map stopped.
- **Items and travel the player way.** They buy, craft, gather, and hunt for what they need, and they walk zone lines, ferries, and warps they can pay for. They do not appear on the other side of the world because a script put them there.
- **No auction house on Freetail.** Leave `AH_ENABLED` false. A bot does not list or bid.

## Population and cohorts

`ENABLED` is the master switch for the whole module. The pool cap is `MAX_ONLINE`. Citizens count toward it and log in first. The four cohorts do not: each has its own online count, on top of the pool.

On one map (Freetail today), leave `MAP_CAP` at 0. That switch is in the scaling group. With it at 0, this cap is `MAX_ONLINE`.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `ENABLED` | false | | The module runs. False logs `bots: disabled` and does not log bots in. | No bot characters. | The module listed in the server's module list, and a `bots.lua` in the server settings. |
| `MAX_ONLINE` | 36 | | How many pool bots, citizens included, stay online while a real player is connected. | About this many bots around the world, plus any cohorts you turned on. | A pool larger than this if you want rotation. Cohort counts are extra. |
| `LOGIN_INTERVAL` | 8 | | Seconds between one bot login and the next. | They appear one at a time, not as a crowd on the same tick. | `ENABLED`. |
| `KEEP_ONLINE` | false | | Test servers only. The pool stays logged in when nobody real is on. | Bots still in the world on an empty server. Leave this false on Freetail. | A restart after you change it. |
| `LOGOUT_GRACE` | 180 | | Seconds after the last real player leaves before bots start logging out. | They linger a few minutes, then leave. | `KEEP_ONLINE` false. |
| `LOGOUT_PER_TICK` | 2 | | How many bot logouts run in one tick. Each one saves the character. | A mass logout is a trickle, not a freeze. | The map watchdog is 2 seconds. This pace stays under it. |
| `LOGOUT_BUDGET_MS` | 50 | | Stop logging bots out after this many milliseconds in one tick. The rest wait. | Same trickle. A busy tick does not spend itself on saves. | `LOGOUT_PER_TICK`. |
| `ROTATE_MINUTES` | 20 | | Every this many minutes, one bot who is not in a party logs out and another comes in. 0 turns rotation off. | A face in town changes now and then. Someone in a party is left alone. | A pool larger than `MAX_ONLINE`. |
| `SESSION_MIN` | 20 | | Each login rolls a session at least this many minutes. | A bot you just saw is still around for a while. | `SESSION_MAX`. |
| `SESSION_MAX` | 120 | | The session is at most this many minutes. At the end the bot logs out once it is free. 0 turns sessions off. | A bot finishes a fight, then leaves, and another can take the slot. | `SESSION_MIN`. |
| `CATCH_UP` | false | Forced off | Experience for time offline, once, on the next login after at least an hour away. | A bot who was gone comes back a bit stronger. Fresh start never does this. | The bot was away at least an hour. Fresh start pays nothing. |
| `BOTS_PER_PLAYER_ZONE` | 10 | | Unpartied bots kept in every zone a real player is standing in. 0 turns that off. | A few bots in your zone even if their camp is elsewhere. They are not placed on top of you. | `PLAYER_LEEWAY` is how close that placement may come. Bots under `SOLO_BELOW` are left in the starter areas. |
| `CROWD` | false | Forced on | Fresh level-1 logins are spread across the three nations and both starter zones of each. A nation that already holds about a third of the online level-1 bots waits a few minutes, then those bots log in anyway. Below `SOLO_BELOW` they hunt with no real player in the zone, on different camps, and they do not all claim one mob. | Starter zones are not one nation's crowd on one mob. | `SOLO_BELOW`. Party bands are unchanged: at level 10 they still go to the Dunes. |
| `CITIZENS` | 0 | | How many pool bots are townsfolk. 0 turns the feature off. The rows with the lowest character ids are the citizens. They log in first, count toward `MAX_ONLINE`, and stay in one city. They walk, sit, and talk. They never party or hunt. | People in the city who are not adventuring. | `CITIZEN_ZONE`. They are not part of the fresh-start character wipe. |
| `CITIZEN_ZONE` | 230 | | The city they live in. 230 is Southern San d'Oria. | Citizens in that city. | `CITIZENS` above 0. |
| `CITIZEN_JEUNO` | 0 | | How many of those citizens live in Lower Jeuno instead. 0 leaves all of them in `CITIZEN_ZONE`. | A few faces in Lower Jeuno. | `CITIZENS`. The Jeuno ones are the first of that count. |
| `CITIZEN_SAY_MINUTES` | 4 | | About how often each citizen speaks in say, and only with a real player within 30 yalms. 0 turns the talk off. The lines are fixed. They do not come from the chat model. | A nearby citizen says something now and then. | `CITIZENS`. |
| `CITIZEN_TRAVEL` | false | | A citizen sometimes visits another city or town, then comes home. From Jeuno the visit that fits on the road is San d'Oria. A dungeon is not used as a road. | A familiar citizen missing from home, then back. | `CITIZENS`. The walk uses the same planner as other travel. |
| `CITIZEN_TRAVEL_HOURS` | 4 | | Real hours between one citizen's trips. 0 is treated as 4. | Visits are rare. | `CITIZEN_TRAVEL`. |
| `CITIZEN_TRAVEL_MAX` | 3 | | How many citizens of one home city may be away at once. 0 lets none leave. | At most this many missing from that city. | `CITIZEN_TRAVEL`. |

### Cohorts

A cohort is a roster that parties and travels with itself. The number on the pool row is `key_bot`: 1 Keystone, 2 Yamato, 3 Famiglia, 4 Vanadiel's Harem. 0 is the ordinary pool.

With the switch off, Keystone rows become ordinary pool bots. Yamato and Famiglia stay offline and are not logged in as pool bots. Harem rows go back into the ordinary pool. Turning a switch off does not clear a flag already stored in the table.

None of these counts are part of `MAX_ONLINE`. On a split, each group logs in only on the map that serves its home city's meeting zone.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `KEY_BOTS` | false | | Keystone: up to `KEY_BOTS_POOL` flagged, `KEY_BOTS_ONLINE` kept online. While this is on, they are the bots who party together and who follow into Sky, Sea, and Dynamis. | A Bastok-based linkshell of high-end players, if you also turn endgame on. With it off, those rows are ordinary bots. | The pearl name in `KEY_LINKSHELL`. Endgame still needs its own switches. |
| `KEY_BOTS_POOL` | 50 | | How many pool rows stay flagged Keystone. Missing flags are filled once, highest level first. The fill does not clear a flag. | The roster size, not how many you see at once. | `KEY_BOTS`. While `FRESH_START` is on the fill does not run, so a reset cannot flag level-1 pool bots into Keystone. `ENDGAME_WAKE` by itself does not stop the fill. |
| `KEY_BOTS_ONLINE` | 25 | | How many Keystone bots stay online. A logout is replaced by another key bot. They do not count toward `MAX_ONLINE`. | About this many Keystone characters in the world. | `KEY_BOTS`. |
| `KEY_LINKSHELL` | Keystone | | Pearl every key bot wears. Letters only. An empty name turns that shell off. | A Keystone pearl, including on people who also wear Wanderers. | `KEY_BOTS`. |
| `KEY_HOME` | bastok | | Where idle Keystone members gather. `bastok`, `sandoria`, or `windurst`. | They meet in that nation's city. Bastok meets in Bastok Markets. | `KEY_BOTS`. |
| `JP_BOTS` | false | | Yamato: 18 Japanese-speaking bots, parties and endgame only with each other. | A San d'Orian linkshell that speaks Japanese. With the switch off they stay offline. | `JP_LINKSHELL`. Chat uses `JP_LLM_MODEL` when that is set. |
| `JP_BOTS_ONLINE` | 18 | | How many Yamato bots stay online. They do not count toward `MAX_ONLINE` or the Keystone count. There is no spare roster: the 18 stay up. | All of them, when the switch is on. | `JP_BOTS`. |
| `JP_LINKSHELL` | Yamato | | Pearl every Yamato bot wears. Letters only. Empty turns that shell off. | The Yamato pearl. | `JP_BOTS`. |
| `JP_HOME` | sandoria | | Where idle Yamato members gather. `bastok`, `sandoria`, or `windurst`. | They meet in Southern San d'Oria when this is sandoria. | `JP_BOTS`. |
| `JP_ONLY_MINUTES` | 10 | | How often one player hears "jp only". Other lines from them are ignored until this many minutes pass. | A tell in English gets a short refusal, then quiet. | `JP_BOTS` and chat. |
| `JP_LLM_MODEL` | empty | | Yamato's chat model. Empty uses `LLM_MODEL`. | Their replies come from that model. | `CHAT_ENABLED` and `JP_BOTS`. |
| `WINDY_BOTS` | false | | Famiglia: 18 Tarutaru. Parties and endgame only with each other. | A Windurst linkshell. With the switch off they stay offline. | `WINDY_LINKSHELL`. |
| `WINDY_BOTS_ONLINE` | 18 | | How many Famiglia bots stay online. Separate from the other caps. The 18 stay up. | All of them, when the switch is on. | `WINDY_BOTS`. |
| `WINDY_LINKSHELL` | Famiglia | | Pearl every Famiglia bot wears. Letters only. Empty turns that shell off. | The Famiglia pearl. | `WINDY_BOTS`. |
| `WINDY_HOME` | windurst | | Where idle Famiglia members gather. `bastok`, `sandoria`, `windurst`, or `jeuno`. | They meet in Windurst Woods when this is windurst. | `WINDY_BOTS`. |
| `HAREM` | false | | Vanadiel's Harem: women who hunt, roster `HAREM_SIZE`, home Jeuno. | A Jeuno linkshell. With the switch off those rows are ordinary pool bots. | `HAREM_LINKSHELL`. |
| `HAREM_ONLINE` | 18 | | How many Harem bots stay online. Separate from the other caps. | That many Harem characters. | `HAREM`. |
| `HAREM_SIZE` | 25 | | How many pool rows may be flagged into the Harem, and how many pearls that shell holds. | The roster, not the online count. | `HAREM`. |
| `HAREM_LINKSHELL` | VanadielsHarem | | Pearl every Harem bot wears. Letters only. Empty turns that shell off. | That pearl. | `HAREM`. |
| `HAREM_HOME` | jeuno | | Where idle Harem members gather. `jeuno`, `bastok`, `sandoria`, or `windurst`. | They meet in Lower Jeuno when this is jeuno. | `HAREM`. |

### The Sages

The Sages are a few ordinary pool rows (`key_bot` 0) with `bot_pool.sage` set. They wear the players' linkshell (`PLAYER_LS_NAME`) and no group's pearl, and they stay online. They are filled once at start from level-75 cards of helper jobs: White Mage, Red Mage, Thief, Paladin, Bard and Ninja, one of each in turn. Fresh start wipes them like any bot. Under 75 they level the player way and still answer questions. A Sage helps only at or above your level, and the NM's. Below that it says it is too low. A level-75 Sage logs in in a city where no other Sage is standing. The rest of the time it plays like any pool bot.

In that shell, or by tell, one Sage answers a plain game question in one short line: chocobo stables and the license, the subjob quests, the airship pass, and where to level at a given level, from the bots' own camp table. Anything else gets "not sure, try bg-wiki". A help request ("can someone help me camp Leaping Lizzy", "help with the Ruby quest", "need help with Bastok 2-3", "escort me to Jeuno") goes through `HUNT_HELP`'s flow. Up to two free Sages say they will come, invite you, and walk there. An NM is a camp, and you get the drop. A quest, a mission or an escort means they walk with you and fight what you fight. They do not talk to NPCs or trade quest items for you. If nobody is free, one Sage says "all busy right now, try again in a bit", once. They leave when you say thanks or done, when you leave the party, or after 2 hours. `HUNT_HELP` itself can stay off.

The players' pearl comes from the server module `player_linkshell.lua`. It has its own switch, `PLAYER_LS`, which is off by default. The shell comes from the one-time SQL `2026-11-29_player_linkshell.sql`. Pool bots never get the pearl from the module.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `SAGE_BOTS` | false | Wiped like the rest. They level toward their card | Flags up to `SAGE_BOTS_ONLINE` helper-job pool rows as Sages, keeps them online and in the players' shell, and has them answer there and by tell. False: none is flagged, none answers. | Short answers in the shell, and one or two bots who come to help when asked. | `PLAYER_LS_NAME`. The pearl on real players needs the server module's `PLAYER_LS`. |
| `SAGE_BOTS_ONLINE` | 5 | | How many Sages stay online, 4 to 6. They do not count toward `MAX_ONLINE`, `MAP_CAP`, or the cohort caps. | That many Sages in the shell. | `SAGE_BOTS`, and that many level-75 helper cards in the pool. |
| `PLAYER_LS_NAME` | Waypoint | | The players' linkshell. Letters only. The bot module makes it if the SQL has not, and the Sages wear it. | The Waypoint pearl. | `SAGE_BOTS` for the bots. The server module reads the same name. |

### The Crafters

The Crafters are eight ordinary pool rows (`key_bot` 0), one per craft: Woodworking, Smithing, Goldsmithing, Clothcraft, Leathercraft, Bonecraft, Alchemy, and Cooking. `bot_pool.crafter` is 1 through 8. They are filled once at start, the same way the Sages are, and they are not counted in `MAX_ONLINE`. They stand in Lower Jeuno by the auction house, a few yalms apart. They do not join parties, recruit, change jobs, run missions, or take a free-time activity. A shout only reaches the zone they are standing in.

A real player who shouts there for an item ("can anyone craft a Bronze Sword", "need a smith to make a Xiphos", "cook me a sushi") gets one /tell from the crafter whose recipe makes it. "I can make a Bronze Sword for you. Meet me at Lower Jeuno, by the auction house." If the player is already in Lower Jeuno, the tell says the crafter is coming to them. The crafter synthesizes with the same packet a craft trip uses, then offers the result in a trade. The player has to accept the trade window and confirm. If the player is not in reach within 5 minutes, one tell says so and the request is dropped. A trade window the player opens but never confirms is cancelled after a minute. Only the requesting player's window is kept; anyone else's trade request is declined. A recipe above the crafter's skill gets one short tell and nothing else. With no recipe, the tell goes out only when the shout names a craft or uses a craft word (craft, synth, cook, smith, weave); "anyone want to make a static?" gets nothing and stays with chat and hunt help. A shout that starts "can make", "i can make" or "selling" is a player advertising and is ignored. Shouts from bots are ignored. While the materials were granted, a request that ends without a hand-off drops leftover copies of the result and unused materials (`bots: crafter <name> dropped <n> leftover stacks from <item>`), so the bag does not fill. A bag too full for the materials ends the request at once with one tell, logged `bots: crafter <name> bag full (<free> free, <needed> needed for <item>)` once until there is room. One request is worked at a time. Up to three more wait, and each is told their place ("You're number 2"). A fourth is told the queue is full. That queue of three is while `CRAFTER_FREE` is true (the default): the crafter is given the materials, and the player only trades the finished item.

With `CRAFTER_FREE` false, the tell names the recipe's materials and crystal and asks the player to trade them. A trade is taken only when it is exactly what is still owed, with nothing extra. A recipe that needs more than eight item slots may be paid in parts: a partial trade of what is still owed, with nothing extra, is accepted and the tell names the rest. Anything missing, extra, or too many of a recipe item is named in a tell and the trade is cancelled so the items go back. A recipe key item the crafter does not have is learned before any materials are taken; a trade offered while that key is missing is cancelled and the materials stay with the player. Paid requests wait until the kit is ready. It then synths and trades the result the same way as the free path. A broken synth gets a tell, and whatever materials survived are traded back. A return or a finished item the player does not confirm is offered again until the deadline. What cannot be handed back by then is remembered on the crafter, told as held, and offered the next time that player is in range, shouts, or sends a tell, including after the crafter logs out and comes back. The crafter never drops a player's materials or a paid result. Putting extra gil or items into a hand-off or a return cancels that window and the offer goes out again. What the synth lost stays lost. The request waits five minutes for the materials, then one tell and it is dropped; materials already taken are held and offered back. Shouting again for the same item while it is queued or being made gets no second tell. A shout for a different item while one is already waiting gets one tell. A player who has gone offline is dropped from the queue. One request per player across the eight crafters. Up to five wait behind the one being served, and each is told their place. A sixth is told the queue is full. Log lines: `asked <player> for <materials> (<item>)`, `took the materials for <item> from <player>`, `took part of the materials for <item> from <player> (still ...)`, `declined the trade for <item> from <player> (<why>)`, `synth broke for <item> (nothing left)` or `returning <materials> of <item>`, `handed back what was left of <item> to <player>`, `handed back part of <item> to <player> (still ...)`, `offering <item> to <player> again (trade not confirmed)`, `offering <item> back to <player> again (trade not confirmed)`, `owes <materials> to <player> (<item>)`, `returned <materials> to <player>`, `could not return owed items to <player> (not in bag)`, `cancelled the return of <item> for <player> (player added items)`, `cancelled the hand-off of <item> for <player> (player added items)`, `dropped offline <player> from the queue`, and `gave up on <item> for <player> (no materials)`.

The kit is granted once per character: that craft at the server's craft cap (`CRAFT_COMMON_CAP` plus `CRAFT_SPECIALIZATION_POINTS`, held to the rank cap), the apron and whatever gloves, ring, and belt that craft has in `item_basic`, the guild key item, guild membership, and a stack of that craft's crystal. Each grant is logged. While `CRAFTER_FREE` is true, the materials for a request are granted the same way. Fresh start does not turn `CRAFTER_BOTS` on, and it does not change `CRAFTER_FREE`.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `CRAFTER_BOTS` | false | Not forced on | Flags one ordinary pool row per craft, keeps those eight online beside the pool cap, and has them answer a craft shout in Lower Jeuno. False: none is flagged, none answers. | Eight crafters by the auction house. A shout for an item gets one tell, then a synth and a trade. | Eight ordinary pool rows. Lower Jeuno on this map. |
| `CRAFTER_FREE` | true | | While the crafters are on, a request's materials are granted. False: the player trades the recipe's materials and crystal, the crafter synths, and trades the result back. A trade is taken only when it matches what is still owed. A recipe that needs more than eight item slots may be paid in parts. Extra or missing items are cancelled, with a tell. A broken synth trades back what survived. What cannot be handed back is held and offered later, including after the crafter logs out. Five may wait. One request per player. | With the default, the item is made without the player supplying crystals or ingredients. With it false, they trade the materials and get the result back. | `CRAFTER_BOTS`. |

### Filler bots

A few ordinary pool rows stand in Lower Jeuno and fill the healer role for a party that would otherwise sit on a low healer or disband short. `bot_pool.filler` is 1. They are flagged once at start, the same way the Sages and the crafters are, and they are not counted in `MAX_ONLINE`. A card is eligible when its main job is white mage, or its subjob is white mage, red mage, or scholar and the card already has that subjob. A Sage, a crafter, a key bot, or a cohort row is never flagged. Version 1 is the healer only. A tank or a support filler would be another flag predicate and another request, using the same invite, warp, Level Sync, and release.

Setup runs once per character: the job becomes white mage if it was not, the level becomes the server level cap, and the white mage spells that level can cast are learned. Each of those is logged `bots: <name> granted level N (unblock: filler setup)` and, when the job changed, `bots: <name> granted WHM (unblock: filler setup)`. Gear is whatever the ordinary gear plan picks after that. They do not join ordinary recruiting, shout for a party, or walk errands.

An all-bot party whose leader would log `has only a low healer` and found nobody, or an all-bot party about to log `disbands: short`, may take one free filler when there is a seat and Level Sync can be set (the server's `LEVEL_SYNC_ENABLE`, and someone in the leader's zone at level 10 or higher). A party with a real player in it, invited to it, or led by one does not ask, and neither does a Keystone, Yamato, Famiglia, or Harem party. A seat held for a real player, or an invite already out to one, is left alone. A real player can still invite a free filler the way they invite any pool bot. That filler plays at its own level and is not Level Synced. An invite to a filler already Level Synced on a call is refused, and the filler stays with that party. The bot leader invites the filler. With `UNBLOCK_GRANTS` off the filler walks. A call that has not arrived in 10 minutes ends, the party is told nothing new, and the filler walks home. With it on, the filler is moved to the leader's zone (`warped to <zone> (unblock: filler)`) and back to Lower Jeuno afterwards (`unblock: filler reserve`). A warp is not sent into Dynamis, Sky, Sea, a Mog House, an instance, or a battlefield, and a dead filler is not warped. The party leader then Level Syncs to the highest other member in that zone, through the same party packet a player uses. A party that is already synced is synced again so the filler is included. If the server cannot sync (no one at level 10 in the leader's zone, the designee is elsewhere, or a member has level restriction, subjob restriction, confrontation, or battlefield), one line names that reason and the post ends. Until that sync is on, the filler is not counted in the party's level band. One line each way: `bots: <filler> fills healer for <leader>'s party (avg N)`, `bots: <filler> leaves <leader>'s party (<why>)` once that line was said, and `bots: <filler> drops <leader>'s call (<why>)` when it was not. The why is `a real healer`, `party ended`, `2 hours`, `a real player's invite`, `a real player`, `left the map`, or `became the leader`. A give-up is `invite never sent`, `invite refused`, `invite not accepted`, `left the party`, `party full`, `party disbanded`, `wrong leader zone`, or `level sync failed`. The short-party timer and the two-hour limit still run. Any post that ends without the filler staying, including one missed warp, is quiet for 30 minutes. A leader in a Mog House or a battlefield is a hold until the 10 minute window, not a block that lasts forever. The low-healer line is still printed while a filler is there.

Once an hour: `bots: fillers: online N, busy N, posted N, requests N, refused N, warps N, joins N, gave up N (reason), avg arrive M min` (or `avg arrive n/a` when nobody arrived, and no reason when nobody gave up). `busy` has said the fills line and is still in that party (a filler in a real player's party, with no post, counts here too). `posted` is on a post and has not said the line, including one who already accepted and is still on the way. `refused` counts a request that found no free filler. `gave up` is the reason a post was dropped (invite never sent, invite refused, invite not accepted, left the party, party full, party disbanded, wrong leader zone, level sync failed); the parenthetical is the most common one that hour. A post is warped at most twice. Any give-up leaves that party alone for 30 minutes. Leave `FILLER_BOTS` false on Freetail.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `FILLER_BOTS` | false | Not forced on | Flags up to `FILLER_BOTS_ONLINE` ordinary pool rows, keeps them online in Lower Jeuno beside the pool cap, and sends one to an all-bot party that has only a low healer or is about to disband short. A party with a real player does not ask. The filler is a white mage at the level cap and Level Syncs down to that party. False: none is flagged, none is called. | A white mage joins a short or low-healer bot party and fights at that party's level, then leaves when the party has its own healer, ends, or two hours pass. | `LEVEL_SYNC_ENABLE` on the map. `UNBLOCK_GRANTS` for the warp; without it the filler walks. A card that is white mage, or that already has a healer subjob. Lower Jeuno on this map. |
| `FILLER_BOTS_ONLINE` | 4 | | How many fillers stay online, 1 to 8. They do not count toward `MAX_ONLINE`, `MAP_CAP`, or the cohort caps. | That many white mages waiting in Lower Jeuno. | `FILLER_BOTS`, and that many eligible cards. |

### Talking

Chat is optional. Bots still play with `CHAT_ENABLED` false. Personalities live on the pool row. A hosted chat service needs its own address and a key. Keep the key in the private settings file.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `CHAT_ENABLED` | false | | Bots answer tells, party chat, and linkshell chat, and they answer say, shout, and yell when someone names them. | They talk. False, they stay quiet. | The chat program named in the settings comments, running on this machine, or a hosted service. |
| `LLM_URL` | local chat service | | Where chat requests are sent. The example points at a program on the same machine. | Nothing by itself. Wrong address, they go quiet. | `CHAT_ENABLED`. |
| `LLM_API_KEY` | empty | | Sent with the request when a hosted service requires one. Empty is right for the local program. | Nothing in the world. | Keep it private. |
| `LLM_MODEL` | empty | | Model name. Hosted services require one. The local program ignores it. | The voice of the replies, when a model is named. | `CHAT_ENABLED`. Yamato can override this with `JP_LLM_MODEL`. |
| `LLM_TIMEOUT` | 30 | | Seconds to wait for a reply. | A slow service means a late answer, then they give up. | `CHAT_ENABLED`. |
| `LLM_THINK_TOKENS` | 0 | | Extra room in the reply for a reasoning model, whose thinking counts against the limit. 0 for ordinary models. | A reasoning model can finish a sentence. Others are unchanged. | `CHAT_ENABLED`. |
| `LLM_ORDERS` | false | | The model reads party chat for requests ("pull", "camp here", "cure me") and picks who does what. The game still checks the plan before anyone acts. False uses keyword matching. | A bot in your party does what you asked, or ignores a request that fails the check. | `CHAT_ENABLED`. |
| `CHAT_PARTY_MINUTES` | 4 | | About this often a bot in your party starts small talk, and sometimes after a fight. 0 turns that off. | Party chat from them, not only answers. | `CHAT_ENABLED`. |
| `CHAT_SHOUT_MINUTES` | 10 | | About this often a bot without a party shouts for one, when real players are in its zone. 0 turns that off. | Looking-for-party shouts. | `CHAT_ENABLED`. |
| `LINKSHELL` | Wanderers | | Half the pool wears this pearl. A tell to one of them asking for a pearl invites you in. Letters only. Empty turns it off. | A Wanderers pearl on many bots, and a pearl if you ask. | `CHAT_ENABLED` for linkshell chat. The shell itself is separate from chat. |
| `CHAT_LINKSHELL_MINUTES` | 6 | | About this often someone in that shell says something, while a real player wears the pearl. 0 turns that off. | Linkshell chatter while you are wearing it. | `LINKSHELL` and `CHAT_ENABLED`. |

## Parties and camps

Under level 10, bots solo in a starter zone and do not form a bot-only party. That part is `SOLO_BELOW`. From level 10, a bot who wants a party walks to the gathering spot for its level band and invites from there. The first party camp is Valkurm Dunes. The Dunes rule itself has no off switch. It is described with the other always-on behaviour. How parties form, pull and travel is in the party sections below the switch table.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `CAMP_CHANCE` | 70 | | Percent of logins that start at a camp for the bot's level instead of the pool's home. | Many bots are already at a camp when you arrive. | Fresh start does not place anyone from the card's level, so a stored high level cannot drop a new body into a high camp. |
| `HUNT` | false | | Bots without a party hunt monsters near their level, in zones with real players. | Solo bots fighting nearby. | A real player in the zone, unless `SOLO_ACTIVE` or `CROWD` covers a low-level solo, or `ACTIVE_EVERYWHERE` is on. |
| `BOT_PARTIES` | false | | Unpartied bots in a zone with real players start a party, recruit up to six, and head to a camp. | Bot parties forming and walking out. | `PARTY_LEVEL_SPREAD`. Bots under `SOLO_BELOW` are not recruited into these. |
| `CAMP_TABLE` | true | | Parties camp from the level table and move on as they level. False keeps the older camp pick. | A party in the Dunes in the teens, then later camps as they ding. | The Dunes start still applies. `CAMP_MOVE_CHECK_SECONDS`. |
| `CAMP_MOVE_CHECK_SECONDS` | 60 | | Seconds between "is it time to leave this camp" checks, besides the check right after a kill. | They do not stand on a camp they have outlevelled for long. | `CAMP_TABLE`. |
| `PARTY_LEVEL_SPREAD` | 3 | | Levels. Every member stays within this of the leader's level when the party started. Highest minus lowest is at most twice this. Invites use it. | A party of similar levels. | `BOT_PARTIES`. |
| `PARTY_RECRUIT_MINUTES` | 20 | | A party still short of six after this long disbands, and that leader waits this long before starting another. 0 never disbands. | A short party gives up and tries later. | `BOT_PARTIES`. |
| `SOLO_BELOW` | 10 | | Bots below this level solo in a starting area and are not put in bot-only parties. 0 turns that off. | No full bot party in the starter zones. | `CROWD` and `SOLO_ACTIVE` use this same line. |
| `SOLO_ACTIVE` | false | | Those soloing bots hunt even when no real player is in their zone. False leaves them idle until someone is. | Starter zones have hunting bots before you zone in. | `SOLO_BELOW`. |
| `INVITE_SEEKERS` | false | | A bot party at a camp, or in a fight, tells one seeking player it has room, then invites. A tell of "no invites" stops that until the map is restarted. | A party invite, or a tell that they have room. | `BOT_PARTIES`. Your seek flag. |
| `LEVEL_WINDOW` | 10 | | Levels. The "keep a few bots near players" pass will not send a bot further than this from the player, and logins prefer it. Invites use `PARTY_LEVEL_SPREAD`, not this. | The bots placed in your zone are within about this many levels of you. | `BOTS_PER_PLAYER_ZONE`. |
| `ALLIANCE` | false | | A bot party may join a real player's alliance and stay when that player leaves. False rewrites an alliance invite into a party invite. | You can alliance them. With it off, the invite becomes a normal party invite. | Sky, Sea, Dynamis, and a cohort's own alliance all need this on. |
| `BST_SOLO` | false | | A Beastmaster main at 30 or higher, with the job unlocked, does not seek or join a bot party. It charms a tough mob and fights easier ones, and calls a jug when charm is unsafe. A real player's invite is still accepted. | A beastmaster alone with a pet, not standing in a bot party. | The job unlocked. For a pool card that is Beastmaster, the unlock walk is `PLAYER_JOBS` or fresh start, not this switch. |

`BST_SOLO` is combat behaviour. It sits here because what a player sees is "that job does not join the party."

### Party switches

The default column is what the code uses when the key is missing. Freetail rule: a new feature ships off, and the test server turns it on in its own `bots.lua` first. With a switch off, the bots act as they did before that feature existed. `HUNT`, `BOT_PARTIES` and `INVITE_SEEKERS` are the exception to the table above: the example file sets them to true, but the code treats a missing key as false. Keep the lines from the example.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `PARTY_LOCAL_FIRST` | false | | The whole party-local rule set described below: local recruiting, healer-first, pull caps by party size and healer, camps picked by con window, death and wipe memory, the landing door rule, chained head-outs, the last leg, the stuck camp point, the aggressive-neighbour skip, and the real-player party chat. False keeps the older rules. | Parties that fight where their members are, with fewer wipes and fewer idle camps. | `BOT_PARTIES`. Most rows below need this one. |
| `PULL_CLOCK_V2` | false | | One camp clock replaces every older stall escape (step-up, short-cap lift, composition escape, link lift, dry clock). No pull window ever widens. | A party that finds nothing safe moves to another spot or camp instead of pulling harder. | `PARTY_LOCAL_FIRST`. Ignored without it. |
| `WIPE_GUARD` | false | | Three rules against repeat wipes (S415 R53). A second wipe of one party in one zone within 60 minutes marks that zone for that party for 3 hours, at its level plus 5 and below. A party held by the composition cap over a low healer waits for its healer at 90% MP before a pull (60% before). The link check counts linking monsters along the whole pull, from the target to the camp, whichever way they face. | Fewer parties wiping at the same camp again and again, fewer adds at orc camps. Low-healer parties rest a little longer between pulls and may move off a crowded camp. | `PARTY_LOCAL_FIRST`. Ignored without it. |
| `PULL_WITHOUT_FAR` | false | | A bot member still in another zone, alive or dead on the road, does not hold a camped party's pulls once 4 bot members stand at camp (trusts do not count) and one of them is a real healer: the party's chosen healer, or a WHM, RDM or SCH (WALKS2). Without it each far member holds every pull, and the camp clock, for up to 5 minutes from the moment it joins. The pull is sized by who is at camp, as always. Once the member is in the camp zone it is waited on like any arrival. A party with a real player, a member dead in the camp zone and a weakened member wait as before. | `bots: <leader>'s party does not wait for <member> ([down, ]zone <id>, <n> at camp): it joins on arrival`, once per member and camp. | `PARTY_LOCAL_FIRST`. Ignored without it. |
| `PARTY_GATHER` | false | | A fresh party waits at camp for its first members before the first pull. | The log line `waits for the party`, then `is gathered at camp`. | `PARTY_LOCAL_FIRST` for the wait to start at camp. |
| `RECRUIT_NEAR` | false | | A leader fills seats from the camp zone first, then one zone line out, then two. A bot whose walk would be over `MOVE_HOP_MINUTES` (30) is not invited. | Parties made of nearby bots. | `BOT_PARTIES`. |
| `PARTY_MAKE_ROOM` | false | | A full bot-led party makes one bot leave so a real player in the level range can join. The player asks in a tell, in /say or /party within 30 yalms, or stands within 40 with Seek Party on. | You can join a full bot party. | Nothing else. |
| `CAMP_SPOTS` | false | | GM camp marks from `!botcamp` are used, and `!botcamp off` works on a built spot. | The GM's marked spots are camped. | Nothing else. |
| `MEET_FIX` | false | | A party meet that never gets a route slot logs why, retries, and as a last step travels instantly. A meet across the sea without a ship pass is dropped after ten minutes. | `meet waiting` and `meet walk starts` log lines. | Nothing else. |
| `ZONE_PRESENCE` | false | | Keeps solo hunters, and one party where a party can camp, in the low field zones. A check every 60 to 120 seconds sends at most 8 idle, seeking or town bots. `ZONE_PRESENCE_FLOORS` ("zone=count,...") replaces the solo floors. | Low field zones are not empty. | Nothing. |
| `SAFE_SOLO_PICKS` | false | | An unpartied hunt takes Even Match or easier, and for 30 minutes skips a mob name that killed that bot in that zone. Parties never read this. | Fewer solo deaths. | Nothing. |
| `SOLO_FOCUS` | false | | Under `SOLO_BELOW` (and at least 10), the bot skips supply runs, sells and side activities and stays on the starter hunt. | Starter-zone bots keep hunting. | `SOLO_BELOW`. |
| `SOLO_LOG` | false | | One log line when a solo bot engages, casts under level 20, picks up an add, dies or disengages. | More log lines. | Nothing. |

### Party-local-first: how parties form

With `PARTY_LOCAL_FIRST` on, a party is built from who is near, not from who can be dragged in.

- **Local first.** A forming party fills from the leader's zone, its camp zone and its band's meet zones. It takes at most two members from anywhere else. It never invites a far bot whose walk got stuck or failed in the last 10 minutes, or whose every zone line toward the party is penalised. A member dropped for being unable to reach the party is not invited back for 10 minutes.
- **Heading out.** With three members in the leader's zone, a full party leaves at once and a short party leaves after 2 minutes of recruiting. The members who are apart follow to the camp. Recruiting goes on on the road and at camp. At average level 10 to 14 a short party with three or more here also leaves early when a real player is in the camp it would pick.
- **Apart members.** A member stuck twice, or with no zone change for 5 minutes, is dropped (`can't reach`) and its seat refilled locally. The 15-minute `never reached` kick stays the outer limit.
- **Healer first.** A party with no healer looks for one before anything else: its own zone, then the near bands. The last open seat (the sixth) is kept for a healer. A bot-only party with no healer holds its head-out up to 10 minutes, then leaves anyway with pulls capped at its average level, and keeps recruiting one.
- **Low healers, by job.** A healer is low when it is a white mage at level 12 or under, a red mage or scholar under level 35, or a paladin at any level. A party whose healers are all low, with a melee tank, also looks for a better healer first. (A curing paladin as the tank is not capped by this rule.) If none is free, it fills the other seats as usual.
- **A real player in the party.** The same recruiting, caps and healer hunt apply. A bot leader recruiting for a party with a player in it runs the healer hunt too. A seeker who is not a healer can still be invited into a party that has none.

### Pull levels: party size and healer caps

A party pulls by con, not by a flat level. The window is the same one used to pick a camp, so a party is not sent to a camp whose only prey it may not pull.

- **Tiers.** Full: six at camp with a real healer, Very Tough to Incredibly Tough. Mid: five with a real healer, or six with only a low healer, up to Tough. Low: no healer, or four or fewer at camp, Even Match to Tough. A family mark (below) drops a Full party to Mid while it lasts.
- **Short cap.** With fewer than six at camp, the pull is capped at the average level of those at camp plus a few: three or fewer at camp, plus 0; four, plus 1; five, plus 2; never more than plus 3. Members who step out of range for a moment do not change it (it looks back 10 seconds).
- **Healer cap.** No healer: average plus 0. Only low healers with a melee tank: average plus 1, and a Full party in that case is sized Mid and does not pull linking packs. Since R53 a party with no tank job at all (no warrior, ninja, rune fencer or paladin) counts as having a melee tank: its low healer is healing everyone alone, so the cap applies (a party of mages with a WHM11 pulled lv17 lizards as a Full party before).
- **Low-healer MP floor (`WIPE_GUARD`).** Under the healer cap with a low healer at camp, the ready check waits for every healer at 90% MP, not 60%. The 5-minute ready cap still applies.
- **Low healer at 4 here (R47c).** With a low healer, a melee tank and four or fewer at camp, the cap is average plus 0. The log line says `4 or fewer here: avg+0`.
- **Pull anyway.** A leader saying "pull anyway" (or similar) lifts the composition cap for that camp. Since R44 a real player in a bot-led party can say it too ("pull anyway", "just pull", "pull harder", "go ahead and pull"). It holds until that camp is broken or the leader changes.
- **Asked-for mobs.** A mob a player names still gets pulled.
- **One at a time.** Under the composition cap, no new pull leaves while a monster is on the party.
- **Links and aggressive neighbours.** A target with a linking mob beside it is skipped. Since R49 a target is also skipped when an aggressive monster above the party's top pull level stands within its sight, sound or ambush reach and would not be too weak to aggro the puller, using the server's own aggro rules (sight must be facing). The skip line names the neighbour. This is not applied to asked-for mobs or "pull anyway".
- **Gathering.** With `PARTY_GATHER`, the leader does not make the first pull until three members (or the whole party, if smaller) stand within 40 yalms of the camp, or 4 minutes have passed, then it pulls anyway. With `PARTY_LOCAL_FIRST` the 4 minutes run from the leader's first look at camp. Before R48 they ran from the heading-out, so every walk over 4 minutes arrived late and pulled with the party still on the road. A party with a real player, or told to pull anyway, does not wait.

### Parties with a real player (R44)

A party with a real player follows the healer cap, unless it has a healer that is not low or the player says "pull anyway". When the cap first applies, the puller says it once in party chat:

- No healer: "No healer here, so I'm keeping pulls easy. Say 'pull anyway' or invite a WHM/RDM."
- Low healer: "Our healer can't carry tough pulls yet, so I'm keeping pulls easy. Say 'pull anyway' or invite a WHM."

**Healing questions.** A real player asking in party chat about a healer, or about healing (for example "why are you not healing", "need a whm", "no healer in party"), gets one answer a minute from the leader bot. Plain orders such as "cure me" or "rest" stay orders. The answer depends on the party:

- A seat is free: "No healer yet - I'll look for one." (or "Only a low healer here - I'll look for a better one."), and the healer hunt runs at once.
- The party is full: "...and we're full. I can step out for a WHM/RDM - say 'swap for a healer'."
- No better healer in range: it says so.
- A player leads the party: it tells the player to invite one.

**Swap for a healer.** The player says "swap for a healer". The bot leader (a pool bot) picks the lowest-level bot who is not the leader, the puller, a healer or the only tank, and has it step out once the fight is over, within 5 minutes. It says "<name> steps out - looking for a healer now." That bot is not re-invited for 10 minutes. If nobody can go: "Nobody here can step out for a healer right now."

A party with a player and no pullable prey is told, not abandoned: a bot-led one says "Nothing we can pull safely here - heading to <where>." and moves like a bot party. A player-led one is offered the move, and told it can say "pull anyway" to take harder mobs.

### Camp choice and the pull clock

**Which camp.** The camp is chosen from the level table by the party's tier window (the con window above), cut at the party's own caps. A camp row is picked only when a mob family it lists, spawned in that zone, has levels inside the window. A skipped camp says why: `skips camp <zone>: no prey in lv<a>-<b> (floor <f>)`.

**The camp clock (`PULL_CLOCK_V2`).** Each look at camp records why nothing was pulled: resting, waiting for members, no prey in the window, only unsafe prey, or nothing up. Only the last three count against the party. Resting and waiting for members pause the clock, and a pull or a move resets it. After 6 minutes (longer than a 5-minute respawn) the party moves: the next spot in the zone, the next camp, a lower camp, or none (it waits in town). If it still has not moved 5 minutes after it was due, it drops the camp and picks again. A spot left this way is not camped again for 30 minutes. A real player's party is offered the move, never forced. With the switch off, the older escapes run instead.

**Family death marks.** Two deaths of one party to one mob family in one zone within 15 minutes mark that family unsafe for that party for 30 minutes. Its pulls and field hunts skip that family there.

**Wipe marks.** Three or more members dead within 3 minutes, with at most one left standing at camp, mark the camp zone unsafe for that party at that level and below for 30 minutes. A wipe spread over up to 15 minutes counts too. The mark is that party's only. The next pick skips that camp (`unsafe after a wipe`). Since R53 the mark also holds for the wipe return: a homepointed member does not walk back to a marked camp (`does not head back to <zone>: unsafe after a wipe`), and a leader still standing at a marked bot-only camp drops it once nobody is fighting or dead (`drops its camp in zone <z>: unsafe after a wipe`). Before R53 every wipe return walked the party straight back.

**Repeat wipes (`WIPE_GUARD`).** The second wipe of one party in one zone within 60 minutes marks that zone for 3 hours, at the party's level plus 5 and below (it keeps levelling). Two marks of one wipe within 5 minutes count once (since R52c the second mark does not log or write the guard again). A bot's carried mark is kept over a shorter new one only when it is this party's. The wipe return and the survivor's camp share one list of camps a mark does not take: a real player's party, a `set_camp` order, a mission-trip stop, a player-led camp, a farm, and a leader on an errand or an EG sit.

**The link check.** A target is checked at pull time for linking mobs within 8 yalms. The server puts every linking mob of a family into one zone-wide group, so the bot judges by nearness, not by group size. A mob can still join later, which is why the `party monsters` line exists. The server checks links on every combat tick from where the pulled monster is, and a sight linker links as soon as it turns toward it. With `WIPE_GUARD` the check counts a linking mob within its link radius of the whole pull (the target to the camp), whichever way it faces, with line of sight to that path, within 8 yalms up or down of the path at that point (a slope's height, R52c). The count stops once it is enough to refuse the target.

### Travel to camp

These rules run with `PARTY_LOCAL_FIRST`. The walking itself needs `MOVE_PARTY`.

- **Head-out cap.** A head-out to a camp is judged on real progress and runs at most 25 minutes. The planner itself will not start any walk it thinks is over about 30 minutes.
- **The walk estimate.** A camp is estimated at 15 minutes per foot zone line. A camp more than one line away is over the cap, so a nearer camp is preferred. When no camp is within reach, the party picks the nearest one beyond it: fewest zone lines first, the number of camp spots only breaks ties. That fallback does not look at how many parties are already there. The line says `picks <zone> beyond it (walk ~N min, H zone lines, C camping, W already walking there)`.
- **Chaining.** A head-out that runs out with progress goes on to the same camp, once, within 5 minutes, instead of picking again from mid-route (`chains on to the same camp`). If that camp no longer passes the pick, the normal pick runs (`re-picks: that camp no longer passes the pick`).
- **The last leg.** A leader whose head-out runs out in the camp zone, or one foot line away, short of the spot, gets 10 more minutes, once. Members wait up to 30 seconds for the leader's decision and take its extension. The line says `walks on 10 min to the spot`.
- **The landing door.** After any zone-in (a line, a warp, a home point, login), the planner refuses the door the bot arrived through for 5 minutes. This stops a leader on a landing from being sent back the way it came (it used to send Valkurm parties to Konschtat on their way to Fort Ghelsba). The wait before a head-out covers the leader only. A party walk whose first hop is Valkurm Dunes to Konschtat Highlands, or the reverse, while that arrival door was refused, says `takes zone line <tag> toward <zone> with the landing door refused (<n> s after zone-in, trip <what>, leader|member <name>, goal <zone>, refused door to <zone>)`, once per line and goal per 5 minutes. `<n>` is the seconds when the plan was made. `leader` is this bot; `member <name>` names the party leader. An ordinary onward walk (Selbina to Valkurm to La Theine, or any other road) does not say it. A party plan that starts in Konschtat and cannot take the dead line back to Valkurm adds `, Valkurm line dead (from <zone> to <goal>)` on that plan's first walk line. The goal in the clause is where the walk is going.
- **The landing hold.** A leader who has just landed on a zone line waits out that door hold before heading out: `waits N s before heading out (just arrived on a zone line)`. It is skipped for a party with a real player, and when the party is chaining to a camp here or beyond that door.
- **A stuck camp point.** If the leader's walk to a camp point inside the camp zone is refused, that point is remembered for 30 minutes (eight points per leader) and the leader tries the nearest other point not within 15 yalms of it. If there is none, it stands. A later pick in that zone does not go back to the stuck point. Until WALKS2 most of these lines were not real: a leader walking 55 yalms or more to a camp point with no built spot stopped at the middle of its walk and was judged stuck 30 seconds later. That stop is fixed, so the line now means the walk itself failed.
- **A dead line.** The Konschtat Highlands to Valkurm Dunes line is almost never walkable from the Konschtat side on this server. No route uses it, unless `UNBLOCK_GRANTS` is on: then a route may plan it, the bot walks toward it until the walk gives up at the end of its route, and it is moved to the Valkurm side (`warped to Valkurm Dunes (unblock: Konschtat zone line unwalkable)`). Recruiting and camp reach still count the line as closed. Valkurm to Konschtat works.

## Combat and rest

Sitting to rest is always on. These numbers only tune it. There is no switch that brings back "sit after every spell."

Spell coordination in a party is always on too. These numbers do not turn it off. `HEALER_MP_RESERVE_PCT` is the slice of MP a healer keeps back for a cure.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `HEALER_MP_RESERVE_PCT` | 20 | | Percent. White mage, red mage, scholar, and geomancer with a white mage or red mage sub keep this much MP for an emergency cure. Other spells wait. Cures still spend it. | The healer stops nuking and buffing when MP is low, and still cures. | A party with one of those jobs. |
| `REST_MP_PCT` | 30 | | Out of a fight, a bot sits at or below this MP percent (and on low HP, as before) and stays down until both bars are full. | Mages sit between fights until they are full, not after every cast. | Nothing. The rest rule is always on. |
| `REST_HEALER_WAKE_PCT` | 50 | | HP percent. The party's healer stands early to heal a member below this. | The healer gets up while others are still sitting, if someone is hurt. | A healer in the party. |
| `REST_FIGHT_MP_PCT` | 20 | | In a fight, a magic user with no pet out sits below this MP percent. | A mage kneels mid-fight when MP is very low. | The rest rule. |
| `REST_FIGHT_STAND_PCT` | 50 | | In a fight, that mage stands once MP reaches this. Sooner if the healer rule fires, or if a mob targets them. | They are back up around half MP, not only when full. | `REST_FIGHT_MP_PCT`. |
| `PLAYER_LEEWAY` | 40 | | Yalms. Bots leave a real player's mobs alone inside this, and they are not placed this close to you. They still fight back. | They do not steal your claim from across the camp. They will hit something that is already hitting them. | `HUNT`. |
| `INTERACTIONS` | false | | A real player dealing with a bot: a trade, an invite during fish, craft, or bazaar, a wave, a claimed mob, a spot. False leaves each of those as it was. | They respond to those gestures when this is on. | Nothing else. |
| `LOOT_PASS` | false | | A bot passes one treasure slot a tick while a real player shares its lot pool. | You get first look at the lot. The log, every ten minutes, is `bots: loot pass`. | A real player in that treasure pool. `INTERACTIONS` is what starts a pass for a player in the bot's own party. |
| `LOOT_AFTER_PASS` | false | | Once every real player in the pool has passed, one bot may lot a drop it wants. False keeps passing. | After you pass, a bot lots something it can use. | `LOOT_PASS`. |

Call for Help is always on and is not one of these switches. It is in the always-on section.

## Travel

Two kinds of movement. The `MOVE_*` switches choose when a bot walks a zone line instead of changing zone instantly. `PATH_GUARD` and `DOORS` change how a walk behaves once it has started.

`MOVE_FALLBACK_SECONDS` is the safety valve. A walk with no progress for that long warps, or takes one instant hop. Set it to 0 only when you want a failed walk to stop where it is.

The planner will not start a walk it thinks will take more than about 30 minutes. That limit is built in. The log calls it the hop cap. It is in the glossary.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `MOVE_MISSIONS` | false | Forced on | Mission trips and the hourglass errand walk zone lines. Fresh start walks zone lines even when `MISSIONS` is off, so a trip that does run does not teleport. | You can meet a bot on the road between zones. | `MISSIONS` for the trips themselves, unless fresh start has already forced the walk on. |
| `MOVE_TOUCH` | false | Forced on | On that walk, register one home point or survival guide per hop. | Their home point list grows as they travel. | `MOVE_MISSIONS`. |
| `MOVE_WARPS` | false | Forced on | On that walk, take one home point, survival guide, or Warp spell the bot can pay for. | They warp when they have the gil and the registration, the way a player does. | `MOVE_MISSIONS`. A few gil. `SMALL_PURSE` leaves enough for a cheap warp when that is on. |
| `MOVE_SHIPS` | false | Forced on | On that walk, buy a ferry ticket and ride the schedule, board an airship the bot already has a pass for, and take a spire or Delkfutt exit. | Bots on the dock and on the boat. An airship only if they already hold the pass. | `MOVE_MISSIONS`. Gil for a ferry ticket. A pass is not bought here. |
| `MOVE_SERVICES` | false | Forced on | On a walk that is already using the planner, rent a chocobo or pay an outpost teleporter the bot has unlocked. The chocobo licence quest runs once when a route wanted a chocobo. | A bot on a chocobo, or at an outpost. | The licence is Chocobo's Wounds. The feeding steps wait on the game's day timer, so a licence is not finished in an hour. |
| `MOVE_FREE` | false | Forced on | Hunting, roaming, fishing, crafting, shop, bazaar, auction, and the Dynamis entry zone walk zone lines. Balance and the "place a bot near a player" pass stay instant. The inside of Dynamis stays refused. | Bots walking to a shop or a camp instead of vanishing. | Does not need `MISSIONS`. `AH_ENABLED` stays off on Freetail, so the auction walk does not come up. |
| `MOVE_PARTY` | false | Forced on | Party follow, the recruit yank, a camp head-out, the wipe return, and the starter yank walk zone lines. Sky, Sea, Dynamis, and a Wings of the Goddess past zone still jump. A pair of zones with no zone line does too. | A party walks through the gate together. | Does not need `MISSIONS`. |
| `MOVE_FALLBACK_SECONDS` | 60 | | Seconds without progress before that walk warps or takes one instant hop. 0 leaves a failed walk as a stop. | A bot who cannot find the line still arrives, about a minute later. | One of the `MOVE_*` walks. |
| `PATH_GUARD` | false | | Stuck walks, off-mesh points, crowding, city courtesy, and multi-floor height. False leaves paths as they are. | Fewer bots standing inside a wall or on the wrong floor. It costs a little tick time. | A zone mesh. Turn it off first if path time is the slow part and this is on. |
| `DOORS` | false | | A guild, shop, bazaar, or auction walk clicks a closed door it comes within 3 yalms of. | They open the door instead of standing at it. | The walk that was going to that NPC. |

## Items and crafts

With the player-way switches off, prepare and restock create gear, bags, and spells. On Freetail those switches stay on, either one by one or because `FRESH_START` forces them. Nothing in this group uses the auction house unless `AH_ENABLED` is on, and on Freetail it stays off.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `PLAYER_ITEMS` | false | Forced on | On: gear, ammo, tools, and medicine are bought, crafted, gathered, or hunted. Off: prepare and restock grant them. | A bot at a shop, or fighting with a weapon it earned. Off, the weapon simply appears. | Gil, or a drop. `SHOPPING` for the walk to the NPC. |
| `PLAYER_BAGS` | false | Forced on | On: inventory grows from Gobbiebag. Off: prepare grows every bag to 80. Fresh start leaves inventory at 30 until Gobbiebag. | A new bot with a small bag. | `POOL_ERRANDS` or a cohort, so someone walks the quest. Jeuno fame high enough or the log says the quest is waiting. |
| `NATURAL_MAGIC` | false | Forced on | Skills rise from use. A spell the job can cast and does not know is a scroll from the vendor, or a drop when no vendor sells it. Off: prepare caps skills, grants every spell, sets blue magic, and grants Corsair rolls. | They buy scrolls. They do not show up knowing the whole spell list. | Gil for the scroll. Blue magic is not a scroll. |
| `BLUE_LEARN` | true | | While natural magic is on, a blue mage learns a spell by killing a mob that used it, and then sets the spells it has learned. False leaves a "waits on a mob" line and does not hunt or set blue spells. The default stays true even if the line is missing from the file. | A blue mage goes looking for the mob that uses the spell. | `NATURAL_MAGIC`, which fresh start forces on. |
| `SMALL_PURSE` | false | Forced on | The gil reserve is treated as 0. A purse under 1000 may be spent down to `SHOP_GIL_FLOOR` on one early buy: a weapon if the main hand is empty, then Cure or the job's first scroll, then one cheap armour piece. The usual percent cap does not block a 67 gil scroll. | A new white mage with 80 gil still comes back holding Cure. | `SHOPPING` for the walk. Fresh start forces this on. |
| `SHOP_GIL_FLOOR` | 10 | | Gil that early buy leaves. One lugworm is 9. A few gil remain for a home point warp when warps are on. Ignored while small purse is off. | They do not spend the last coins. | `SMALL_PURSE`. |
| `GATHERING` | false | | Solo bots may gather at a harvesting, logging, mining, or excavation point in the zone. False changes nothing. | A bot at a gathering point. | A point within 80 yalms, and `GATHER_CHANCE`. |
| `GATHER_CHANCE` | 15 | | Percent. Each time a solo bot has nothing to hunt, the chance it gathers instead. | Gathering sometimes, hunting most of the time. | `GATHERING`. |
| `GATHER_INTENT` | false | | S415 R51d. A bot whose gathering tool was just queued free (`gets a <tool> (free: ...)`) or whose tool buy started (`heads to buy a <tool> before gathering`) gathers on its next activity pick. While the free tool is still queued the pick waits (looks again every 15 s, at most 30 min) instead of rolling seeking or farm. R51e: a tool buy (vendor trip) arms this at most once per 30 min, so a failing trip does not repeat; a newly queued free tool always arms it, also when the intent's own gather start queued it. False: the roll goes on as before. | `takes up gather` soon after `gets a <tool>`. | `ACTIVITIES`, `PLAYER_ITEMS`. |
| `FISH_CHANCE` | 10 | | Percent. Same kind of roll as gathering. 0 is off. | A bot fishing. | A rod and bait the bot can use. `SHOPPING` if it has to go buy them. |
| `CRAFT_CHANCE` | 10 | | Percent. Same kind of roll. 0 is off. | A bot walking to a guild. | A recipe it can make. |
| `CRAFT_GUIDE` | false | | Follow the craft guide for this bot's skill. False keeps the older recipe pick. | They synth the next step a player guide would pick. | `CRAFT_CHANCE` or an activity roll that chose craft. |
| `FISH_GUIDE` | false | | Follow the fishing guide for this bot's fishing skill. False keeps the older spot and bait. | They fish where the guide sends that skill. | A rod and bait. |
| `CRAFT_SUPPLY` | false | | On a failed craft, plan one way to get the missing ingredient. False only remembers that it was missing. | They go buy, gather, or farm the missing item. The auction house is one of the plans, and it does not run while `AH_ENABLED` is off. | A craft attempt. Every ten minutes the log can show `bots: craft supply`. |
| `SHOPPING` | false | | A bot short a rod, bait, crystal, or a sold ingredient walks to that NPC and buys it. False leaves fishing, crafting, and the bag clear-out as they are. | Bots in the shop, and a buy message in the log. | Gil above the reserve, unless `SMALL_PURSE` is on. |
| `BOT_FOOD` | false | | Before a party fight or a hunt pull, a bot with no food effect uses a vendor food it holds for its job and level. One try per 30 seconds, and a refusal keeps that wait. Never while engaged, while a mob is already on the bot or its party, while resting or Healing, in a cutscene, zoning, or teleporting. A missing food is added to the next ordinary supply trip, paid from the shop share, up to 12 (3 when the food does not stack), and only at the same counter or an equal-or-cheaper one in that zone that still has the trip's purchases. A purse that cannot buy any is skipped. With `UNBLOCK_GRANTS`, a bot in a party for 2 hours who still cannot afford any gets one small stack, once per 6 hours. The bag keeps about one stack of the food for the current job and level. Off: none of that runs, and no new reads. Leave it false on Freetail. | A bot eating before a pull. A buy line when that supply trip stocks the food. `fed` is an eat whose Food effect landed. | `PLAYER_ITEMS` or `SHOPPING` for the buy. Eating food already held does not need either. `UNBLOCK_GRANTS` for the rare grant. `AH_ENABLED` stays false. |
| `GIL_WAGE` | false | | Keep one stack of each crystal a soon recipe uses, and sell the rest and the junk to an NPC when the purse cannot pay the next core scroll or bronze cap, harness, or solea. A bot party may send one member between pulls. The purge does not delete a stack a vendor would buy. False leaves selling as it is. Not forced by fresh start. The test server turns this on, with `SHOPPING`. | One log line when a sale finishes: `sells N items for G gil at <vendor>`, with `(bought)` or the stop reason when those apply. Off keeps `sells N items to <vendor> for Ng` and `stops shopping:`. | `SHOPPING`. NPC prices only. `AH_ENABLED` stays false. Bazaars are not this wage. |
| `SHOP_GIL_SHARE` | 30 | | Percent. A buy spends at most this much of the gil the bot is holding. | They do not empty the wallet on one purchase. | Ignored for the one early buy while `SMALL_PURSE` is on. |
| `SHOP_GIL_RESERVE` | 1000 | | Gil left untouched. Below this, the bot does not buy. | A poor bot does not shop. | Treated as 0 while `SMALL_PURSE` is on. |
| `ACTIVITIES` | false | | What a bot does with no party: solo, farm, gather, fish, craft, seek a party, bazaar, or auction, using the weights below. False keeps the older hunt, seek, and in-view gather. | Solo bots with a visible job, not only combat. | The matching chance switches for fish, craft, and gather. Auction weight does nothing while `AH_ENABLED` is off. |
| `FARM_MINUTES` | 30 | | A material farm ends after this many minutes. | They hunt one drop for a while, then stop. | `ACTIVITIES`, and a farm weight. |
| `ACTIVITY_WEIGHTS` | see below | | How often a free bot picks each activity. Seeking is the largest so parties can still fill. | More seekers than crafters, with these defaults. | `ACTIVITIES`. A missing key keeps the built-in weight. |
| `BAZAAR` | false | | Jeuno bazaars for fishers (Port Jeuno), crafters, and gatherers (Upper Jeuno). False changes nothing. | A priced bazaar in Jeuno. | Something left from a fish, craft, or gather trip. |
| `BAZAAR_MARKUP` | 4 | | Times the vendor sell price when the item has no completed auction-house sales. | The price tag. | `BAZAAR`. On Freetail the auction book is not the source, because the auction house stays off. |
| `BAZAAR_SIT_MINUTES` | 120 | | How long the bot sits after pricing, or until the bazaar is empty. | A bot sitting on a bazaar for a long time. | `BAZAAR`. |
| `BAZAAR_MESSAGE` | Selling. | | The bazaar comment. | That sentence on the bazaar. | `BAZAAR`. |
| `TOWN_LIFE` | false | | Idle bots in a city walk between landmarks, sit AFK, or bazaar something they already own. False keeps today's stand and the short stroll between NPCs. | Bots walking the city, some sitting still, a few bazaars by the auction house. | A real player in that zone. An empty zone only advances the mood clock. |
| `TOWN_WALK_PCT` | 55 | | Share of the mood roll that walks. The three shares are read together. | More bots on the move. | `TOWN_LIFE`. |
| `TOWN_AFK_PCT` | 25 | | Share of the mood roll that stands or sits still and ignores most chat. Party lines still carry orders. | A bot that does not answer, sometimes with the away flag. | `TOWN_LIFE`. |
| `TOWN_BAZAAR_PCT` | 20 | | Share of the mood roll that opens a bazaar. A bot with nothing the pricer would list walks or sits instead. | A priced bazaar at the city's row, not a trip to Jeuno. | `TOWN_LIFE`. An item already in the bag. |
| `TOWN_BAZAAR_MAX` | 1 | | How many bots may share one bazaar tile. | The row does not stack on one spot. | `TOWN_LIFE`. |

Default `ACTIVITY_WEIGHTS`: solo 22, farm 14, gather 12, fish 8, craft 8, seeking 36, bazaar 10, auction 10. Bazaar applies only while a finished trip left something to list. Auction applies only while `AH_ENABLED` is on.

`FISH_DEBUG` is in the debug group.

**Gather, craft and fish log lines (R51, R51c).** With `PLAYER_ITEMS`, a bot with no gathering tool in its main inventory gets one before it walks:
- `bots: <bot> heads to buy a <tool> before gathering (<price> gil)` when the shop trip starts, then `bots: <bot> buys a <tool> before gathering (<cost>g)` on the actual purchase.
- `bots: <bot> gets a <tool> (free: no vendor | gil short)`: no vendor in reach sells it at all, or the gil above `SHOP_GIL_FLOOR` does not cover it. At most once per bot per 6 hours; the 6 hours survive a logout. Restock adds it, not while zoning or with a full bag.
- `bots: <bot> needs a <tool> before gathering: no vendor in reach | vendor closed | gil short | shop refused (price <n>, gil <n>)`, once per 30 minutes per tool. `vendor closed` waits for the shop to open, no free tool.
- A bought or free tool is kept by the purge and the vendor sell, up to 2 of each. The auction house and bazaar never list gathering tools.
- A pilot `gather` call that stops on the tool is refused with `buying a <tool> first`, `waiting on a free <tool>`, or `needs a <tool> first: <reason>`.
- Craft and fish trips have 30 minutes to reach the guild or the water, then 15 minutes there: `stops crafting: 30-minute walk` / `stops fishing: 30-minute walk` on the way, `... : 15 minutes` at the spot.
- `bots: <bot> skips the fishing shop: <reason>` says why a fishing buy did not start (once per reason per 30 minutes).

**R51d log lines.**
- `bots: <bot> stops farm: no path` (was `zone unloaded`): the farm walk's road failed (over the hop cap, no path, a ship gap) and that zone is held for this bot for 30 minutes (R51e: from the zone the walk started in; the zone the bot stands in is never held). `zone unloaded` now means only a zone not on this map. With `MOVE_FREE`, the farm pick also skips zones past the on-foot cap (or, before that zone's foot table is built, with no zone-line road); R51e: the cap is measured with dungeons open, as the farm walk plans, so a dungeon dropper zone (Palborough, Gusgen Mines) stays a pick. `ACTIVITIES`.
- `bots: <bot> granted <item> x<n> (unblock: needs it for <recipe>, no source)`: `UNBLOCK_GRANTS` and `CRAFT_SUPPLY`. The material followed `needs <item> for <recipe>: none (no source)` (no open vendor, intermediate craft, gather, farm or auction source; a closed vendor falls through to these first; R51e: with `UNBLOCK_GRANTS` a farm counts only when the farm pick has a zone to stand in). `x<n>` is what the gap's own recipe uses less what is held (R51e: also for a non-guide craft). At most one per bot per 30 minutes; the same craft pick then runs again, so `goes crafting` can follow on the same line.
- `bots: <bot> granted <rod> [and <bait> x<n>] (unblock: no rod or bait it can buy[ (guide)][; holds that rod outside the bag], gil <n>)`: `UNBLOCK_GRANTS`. `<n>` is one stack, at most 12 (a lure: 1). R51e: a guide trip that lacks its own bait gets that bait (or no grant), even when the bot holds another. Replaces `has no usable rod or bait` when the fishing shop did not start a trip (rod too dear, vendor closed, no vendor). At most once per bot per 6 hours; the fishing trip starts on the same pick.

**Food (`BOT_FOOD`).** Leave this false on Freetail. On, the hourly line is `bots: food: N fed, N bought, N grants, N skipped (unaffordable)`. `fed` counts an eat that finished (the Food effect landed), not one that only started. A grant is `bots: <name> granted <item> x<n> (unblock: food)`. The bag, bazaar, and auction house keep about one stack of the food for the current job and level; a cook's other dishes, and food from a previous job, sell as before.

## Missions and quests

Nation missions, job unlocks, the subjob quest, limit breaks, and Gobbiebag. Cohort bots walk these when `MISSIONS` is on and that cohort's switch is on. Pool bots walk them when `POOL_ERRANDS` is also on. Fresh start forces the pool walk on. How far a mission goes is still the rank switches below.

With both `FRESH_START` and `GOALS` on, a bot who wants no missions skips them, one who wants some stops after mission 1-3, and one who wants all of them follows the rank switches.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `JOB_CHANGE` | false | | Bots change jobs and level other jobs. False leaves every bot on its pool job, with the subjob level copied from the main. | The same face on a different job a couple of hours later. | `JOB_CHANGE_MINUTES`. With `PLAYER_JOBS` on, a locked job is a quest, not a free unlock. |
| `JOB_CHANGE_MINUTES` | 120 | | Minutes of play between changes. 0 does not wait. | Job changes are rare. | `JOB_CHANGE`. |
| `JOB_LEVEL_SUB_CHANCE` | 30 | | Percent. On a login or a town stop, chance to level the support job when it is under half the home job. | A bot working on a second job. | `JOB_CHANGE`. |
| `JOB_LEVEL_EXTRA_CHANCE` | 15 | | Percent. On a login or a town stop, chance to play an extra job. | An occasional third job. | `JOB_CHANGE`. |
| `JOB_NEVER_CHANGE_SHARE` | 25 | | Percent of bots who never leave their home job. They still take their support job as a sub once they are 18. | Some bots are always the job you first saw. | The sub at 18 needs `SUBJOB_QUEST` when that is on, which fresh start forces. |
| `PLAYER_JOBS` | false | Forced on | On: a job is unlocked by its quest. Off: a job change unlocks it at level 1. | They do the job quest before they wear the job. | The quest's items from vendors, drops, or other quests. Not from a grant, and not from the auction house on Freetail. |
| `SUBJOB_QUEST` | false | Forced on | Support jobs come from one quest, never both. Windurst walks The Old Lady (Vera, in Mhaura). San d'Oria and Bastok walk Elder Memories (Isacio, in Selbina). A party that has started one stays on that one. Off, prepare can still grant the subjob unlock when `JOB_CHANGE` is off. | A bot old enough for a subjob, walking to Mhaura or Selbina, with no sub until the quest is done. | Level 18. `MOVE_MISSIONS` walks the zone lines when that is on. |
| `JOB_UNLOCKS_EX` | false | Forced on | Blue mage, corsair, puppetmaster, dancer, scholar, geomancer, and rune fencer. On: the boarding permit, the cavernous maw, and Adoulin entry, then that job's quest. Off: those seven have no unlock quest. | They do the expansion errand before the job. A job whose expansion is disabled never starts. | `PLAYER_JOBS` or fresh start. This switch does not change the server's expansion flags. |
| `AF_QUESTS` | false | | The first artifact quest for the job they are wearing, once that job is unlocked and at the server's AF1 level (default 40). Walks white mage (Messenger from Beyond), monk (Ghosts of the Past), ranger (Sin Hunting), bard (Painful Memory, and only after Path of the Bard), dark knight (Dark Legacy), thief (The Tenshodo Showdown), and warrior (The Doorman). Only a pool errand bot walks it (`POOL_ERRANDS`; a Harem bot under `HAREM_ERRANDS` while no hunt is on or due): not a crafter, citizen, or Sage at 75, and not a leader still recruiting. A camp party is not walked off (`bots: <name> artifact paused: party`). A party of two or three pool errand bots who have all accepted that same quest walks a group fight: the leader pops only once enough of them are in the zone and close, and each member does their own talk afterwards. After the fight, or after two refusals, they leave the party. The Doorman party stays until every member has its own kill, and each clicks the flap in turn. The artifact gate is separate from a nation gate, so a nation mission keeps walking, and the invites still run when `MISSIONS` is off. A solo pop or living group fight that is too hard waits 5, then 10, then 20, then 40 minutes (`bots: <name> artifact stopped: pop too hard solo (...)`). Those NMs are Marchelute lv 41, Wandering Ghost lv 45, Tros lv 44, Vaa Huja lv 45, and Gavotvut lv 45 (solo needs the NM's level + 2 under `SAFE_SOLO_PICKS`). A group fight under that line arms the `QUEST_GROUPS` gate (`bots: <name> quest gate: artifact <step> needs lv <n> (now <n>): levels first or groups up`). Three bots within 3 of that solo line are invited, and the party takes it (`bots: <name> quest group: tries artifact with <n> more`). The Tenshodo stew has no vendor and no drop: with `UNBLOCK_GRANTS` it is granted (`bots: <name> granted <item> x1 (unblock: artifact thf stew, no source)`). Every artifact wait is on the artifact clock and never holds a nation mission. The walk routes as `mission`, so `QUEST_TRIPS` and the `UNBLOCK_GRANTS` warp apply. Off: that walk does not run. | A white mage, monk, ranger, bard, dark knight, thief, or warrior at 40, then coming back with the weapon. The bard, dark knight, and warrior fights are a small bot party when one bot is under the NM. | The job unlocked and worn. `main.AF1_QUEST_LEVEL`. `QUEST_GROUPS` for Tros, Vaa Huja, and the two Doorman orcs. `UNBLOCK_GRANTS` for the stew. |
| `LIMIT_BREAKS` | false | Forced on | Maat's limit breaks, the first through the fifth (In Defiant Challenge through Shattering Stars). False: nothing in that walk runs. The goal list can still name them as not built yet. It does not change the server level cap, and it does not walk a sixth break. | A bot at the cap, then doing Maat's fight. | Level 50 and the genkai the server already uses. Items the quest asks for, earned in play. |
| `POOL_ERRANDS` | false | Forced on | Pool bots do nation missions, the card's job unlocks, and Gobbiebag. Beastmaster runs only for a card that is Beastmaster. False leaves those walks to cohort bots. | Ordinary bots on mission, not only the named linkshells. | `MISSIONS` for the nation mission. The job quests need `PLAYER_JOBS`. Bags need `PLAYER_BAGS`. |
| `MISSIONS` | false | | Nation missions 1-1 through 1-3, done in game: talk, trade, fight. | Bots on the early mission, in the right zone. | That cohort's switch, or `POOL_ERRANDS` for a pool bot. |
| `MISSION_RANK` | false | | After rank 2, trade crystals to the home gate guard until the next mission's rank bar. | Bots hunting crystals, then trading them in town. | `MISSIONS`. |
| `MISSION_RANK_FARM_MINUTES` | 60 | | Minutes to hunt for a crystal before the bot goes back to normal play for an hour. | The crystal hunt ends. They are back at camp. | `MISSION_RANK`. |
| `MISSION_ABROAD` | false | | Mission 2-1 and the Journey Abroad talks and trades, stopping at the foreign burning circle. | Bots in the other nations, on that mission. | `MISSIONS` and `MISSION_RANK`. |
| `MISSION_BCNM` | false | | Burning-circle registration, the fight, and the win. With the abroad switch, mission 2-3 can finish. False: San d'Oria 1-3 waits at the door, and no burning-circle talk is sent. | A bot party in the battlefield. | `MISSIONS`. |
| `MISSION_TO_RANK6` | false | | Missions 3-1 through 5-2, through rank 6. | Bots further along the nation story. | `MISSIONS`, `MISSION_RANK`, `MISSION_ABROAD`, and `MISSION_BCNM`. |
| `MISSION_BEADEAUX` | false | | Mysteries of Beadeaux, before the Aurastone, when a Qulun key item is missing. Off, the Aurastone step logs the door and waits. | A party in Beadeaux. | `MISSIONS` and `MISSION_TO_RANK6`. |
| `MISSION_CHECK_SECONDS` | 30 | | How often a bot looks for its next mission step. 0 is treated as 30. A trip already walking still moves every tick. | Nothing visible. They do not re-plan the whole mission every tick. | `MISSIONS`. |
| `QUEST_TRIPS` | false | Forced on | Mission, subjob, job, limit-break, Gobbiebag and hourglass walks plan against `QUEST_TRIP_MINUTES` instead of `MOVE_HOP_MINUTES`, and their walk clock restarts at each zone line (a walk stuck inside one zone still ends after `MOVE_HOP_MINUTES`). Off: an errand road priced over `MOVE_HOP_MINUTES` is refused ("route failed (mission): over the hop cap", then "no path" and a 30 min wait), and any errand walk older than that ends, however far it got. | Bots walking long errands (Bastok to La Theine, Tahrongi to Jeuno) instead of giving up at the edge of town. | `MOVE_MISSIONS` (fresh start forces it). Camp, party and free-time walks keep `MOVE_HOP_MINUTES`. |
| `QUEST_TRIP_MINUTES` | 90 | | The errand cap `QUEST_TRIPS` uses. A value at or under `MOVE_HOP_MINUTES` changes nothing. | | `QUEST_TRIPS`. |
| `QUEST_GROUPS` | false | Forced on | A pool bot's nation step that is too hard solo (a battlefield under its solo floor, a farm whose droppers are all above Even Match, an Incredibly Tough fight) is held instead of retried every 5-40 minutes: the bot levels its job (and seeks a party from `SOLO_BELOW`) until the step's level ("quest gate"). The lowest-id bot of the bots gated on the same step, unpartied and within an on-foot walk, invites up to two of them through the normal invite queue when the group can take it (a battlefield: 2 bots within 5 levels of the floor; a farm or fight: 3 bots within 3 levels of the mob). The party then takes the step on the existing party path. A real player's party, an invited bot and a bot on another errand are never picked. A gate ends at the level, in a party whose errand bots on the same step can take it as a group (the same 2 / 3 rule), when the step's items are in hand, when the step moves on, or after 4 h. A bot invited and not joined is not invited again by the same bot for 30 minutes. A Harem bot neither invites nor is invited. | Fewer bots retrying the same battlefield alone; small bot groups for Save the Children or the Fetichism farm. | `POOL_ERRANDS`, `SAFE_SOLO_PICKS` (which refuses the step solo). |
| `HAREM_ERRANDS` | false | Forced on | S415 R52c. A Vanadiel's Harem bot (cohort 4) runs the pool errands (nation missions, job unlocks, Gobbiebag, the goal ladder's errands) whenever it is not on a Harem hunt, and drops the errand when one starts (`bots: harem <bot> drops its <mission|job quest|subjob quest|limit break|Gobbiebag> errand for the hunt`). On a hunt means: its cohort's scheduled meet or run is on and it attends (`EVENT_SCHEDULE`; the half hour before an `nm` night counts, so it is home in time), or it is in a party of 2+ led by a Harem bot (every Harem hunt, king camp and meet party is one). A Harem bot on an errand between hunts is not seeded or invited into a new Harem party; a Harem leader's invite is still taken, and the errand is then dropped. Its goal ladder no longer logs "goal blocked" for nation missions and Gobbiebag (517 lines in Lower Jeuno on 41.5.32). Off: Harem bots have no errand runner, as before. | Harem women on nation missions or the Gobbiebag quest between hunts; none late for a hunt night. | `POOL_ERRANDS` and `HAREM` (ignored without both). |
| `UNBLOCK_GRANTS` | false | Forced on | Owner rule (Dec 8): a stuck errand is moved or given what unblocks it, one log line each: `bots: <name> warped to <zone> (unblock: <why>)`, `bots: <name> granted <thing> (unblock: <why>)`. In WALKS2: the Konschtat Highlands line to Valkurm Dunes (z304), which is almost never walkable from the Konschtat side (7 foot crossings against 380 stalls in one recorded hour), is planned as a road again; the bot walks toward it as far as it can, and when that walk gives up (the 60-second no-progress clock, the 30-second stuck judge, or no path beside the line) a bot that got to the end of its route toward the line is moved to the Valkurm side. A bot that stalls elsewhere in Konschtat is not moved. If the move is refused (a zone-loop hold) it is tried again every 5 seconds for 2 minutes (`bots: <name> warped to Valkurm Dunes (unblock: Konschtat zone line unwalkable)`). Off, that line stays out of every plan, as before. In R52: an errand road still over the cap travels to the goal (never into a zone that killed the bot twice in the last hour); a nation farm step gated too hard solo for 2 h with no group gets its missing item. In R51d: a craft material with no source (one per bot per 30 min), and a fishing rod and/or one stack of bait a bot could not buy (one per bot per 6 h). An artifact trade the seeker cannot start (Tavnazia pass, miner's pendant, pinch of glittersand, pickaxe, Tenshodo stew, or yagudo cherry) is granted the same way: `granted <item> x1 (unblock: artifact <step>, no source)`, at most one artifact grant per bot per 30 minutes, then retried after 10 minutes if the grant did not land. A battlefield is never granted. | A bot that was stuck on an errand appears at the goal, or finishes a farm step it could not fight. | `QUEST_TRIPS` / `QUEST_GROUPS` for the cases above. |

**Notorious monsters are judged by level, not con (owner rule, Dec 8).** Any NM, a mission or quest boss included, checks Incredibly Tough even for a party of the right level. With `SAFE_SOLO_PICKS` on, a nation mission's NM step (Warchief Vatgit) is taken alone only 2 levels over the NM's level, by a party of 2 (or 3+ without a healer) whose lowest member is within 3 levels under it, or by 3+ with a WHM, RDM or SCH within 5 levels under it; otherwise "mission fight too hard solo / for the party" and, solo, a `QUEST_GROUPS` gate. Ordinary mobs (a slay count, a farm dropper, Vushili's Ghoul) keep the con rules. Battlefields use their level floors.

**S415 R52c fixes.** The unblock warp logs `warped to` only when the zone change starts; a refused travel is `route failed (<trip>): over the hop cap (<from> -> <goal>, warp refused)` and the errand backs off. A refused road's line reads `over <cap> min` when the search never priced the goal. A nation NM step waits up to 2 minutes for party members still zoning in before it is judged, then judges the members in the zone; a refusal for a whole party waits 1 hour. A gate that opens never cancels a quest death guard's 2-hour backoff. Bastok 3-1 walks into Beadeaux on every try (a stale zone-in from Beadeaux no longer counts). A farm grant that cannot be made is tried again every 10 minutes (`grant waits: inventory full ...` or `grant failed ...`, once per gate). Gobbiebag and hourglass deaths count toward the death guard and the no-warp zones, and each zone keeps its own deaths.

Two errand safety rules run without a switch (S415 R52). A bot that homepoints while on an errand trip, alone, drops that trip's rest-of-trip instant fallback, so it walks back instead of being moved straight back to the mob that killed it; three deaths on the same step inside an hour back that runner off for 2 hours (`quest death guard`). With `SAFE_SOLO_PICKS` on, an unpartied subjob, job or limit-break runner does not take a Very Tough or worse farm mob ("subjob quest farm too hard solo"). An Area step (Bastok 1-2's geyser) stands on the trigger point itself, not within 4 yalms of it.

## Endgame

Cohort endgame is Sky, Sea, Dynamis, the hourglass, a cohort's own alliance, and the Harem notorious-monster hunts. Each of those has its own switch, default off. `ENDGAME_WAKE` does not turn a duty on. It holds a duty back until six members of that cohort are at the duty's level (75). A member below that level is not pulled into the zone. Fresh start forces the wake on, so a fresh cohort does not walk into Sky.

`EVENT_SCHEDULE` is off by default, and off it changes nothing: a duty still starts whenever its own switch and the wake allow. On, each group runs only in its slots, on the map host's clock. Members meet in the home city about 30 minutes before, the alliance forms, then they travel. A night has about a 10% chance of being skipped or moved one day. Some members sit a night out. Dynamis is not run again inside 72 hours. A player in that linkshell, or who asks a bot when the next event is, hears one line such as "Dynamis Saturday 2pm, meet in Bastok". Following a real player into Sky, Sea, or Dynamis stays open on any night. `HNM_CAMP` is the kings exception: a small Harem party may wait on Fafnir, Adamantoise, or Behemoth when that window is open, and leaves if a real player is camping or has claim. A bad schedule string is logged once and that group's built-in week is used. While the switch is on, a new `EG_FARM` party forms only Tuesday, Thursday, and Saturday at 20:00. Members who sit a night out leave their bot party at the meet and rejoin afterwards. A Sky or Sea alliance still at Hall of the Gods or Al'Taieu when the slot ends breaks up; one further in gets an hour.

**Pop tells and reservations (`HNM_CAMP`).** A real player tells a Harem bot, or says on its pearl or in its party:

- "tell me when Fafnir's up" or "notify me for kings": one tell when that king's window opens ("Fafnir window's open, we're camping in Dragon's Aery") and one when it pops ("Fafnir up! Come to Dragon's Aery"), only while that player is online. "stop notifying me" ends them.
- "when is Behemoth up?": the window in plain words ("Behemoth's window opens in about 5 hours").
- "reserve Ridill": a first-come line per item, checked against the king's own drop list. At a crew kill, the first one in line who is in the treasure pool gets the pass from every bot. Bots never lot a reserved item. One reservation per player per king. A place lasts 3 pops the player misses (not with the crew in that zone while it was up), or 14 days.
- "where am I in line?" and "cancel my reservation".
- A non-king NM: "We're not camping that one."

Rows live in the module's own `bot_hnm_requests` table (created with `CREATE TABLE IF NOT EXISTS` at the first tick, read once, written on each change). Log lines: `bots: hnm requests loaded (n)`, `bots: hnm <king> window opens`, `bots: hnm <king> pops`, `bots: hnm reserve <item> for <charid> (place n)`, `bots: hnm reservation <item> goes to <charid>`, and the two expiry lines.

`EG_FARM` is separate. It is not the cohort wake.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `ENDGAME_WAKE` | false | Forced on | The duties below stay asleep until six members of that cohort are at the duty's level. False: each duty runs exactly as its own switch says. A duty that is false still does not run. | No level-1 bots in Sky or Dynamis. A ready cohort still goes when that duty's switch is on. | The duty switch, `ALLIANCE` for Sky, Sea, and Dynamis, and the cohort switch. |
| `SKY` | false | | Follow that alliance's leader into the Hall of the Gods, Ru'Aun Gardens, and the Shrine of Ru'Avitau. False waits outside. | Bots behind you in Sky, if you led them in. | `ALLIANCE`. With `KEY_BOTS` on, Keystone are the bots who follow. The wake, when it is on. |
| `SEA` | false | | Follow that alliance's leader into Al'Taieu, the Grand Palace of Hu'Xzoi, and the Garden of Ru'Hmet. False waits outside. Independent of Sky. | Bots behind you in Sea. | `ALLIANCE`. The wake, when it is on. |
| `DYNAMIS` | false | | Enter classic Dynamis with that alliance through the trail markings, after a real player is already inside. False waits outside. | They come in after you, not before. | `ALLIANCE`. The wake, when it is on. |
| `HAREM_NM` | false | | The Harem hunts its notorious-monster list, and asks a real player of that level in first. False keeps ordinary camps. | A tell or a party from the Harem before they go, and a claim left for a real hunter who was already there. | `HAREM`. The wake, when it is on. |
| `HUNT_HELP` | false | | A hunt member in the zone, or a neighbour for a shout, answers a real player's request to help kill a notorious monster. They party up, walk to the placeholders, and pass the NM's drops. | A tell back, an invite, and bots at the camp. False, a shout for help stays chat. | A hunt member online: Harem, or another city group that is not in an event. |
| `KEY_ALLIANCE` | false | | Keystone, Yamato, or Famiglia parties ally on their own, led by the bot holding the entry item. False leaves alliances as they are. | Three full parties of the same linkshell, allied, without you forming it. | `ALLIANCE` and that cohort's switch. The wake, when it is on. |
| `KEY_ALLIANCE_MINUTES` | 5 | | How often that leader looks for other full parties of the same cohort. | They do not form the alliance the same minute the party fills. | `KEY_ALLIANCE`. |
| `KEY_ALLIANCE_IDLE_MINUTES` | 30 | | Break that alliance if no event zone was entered. 0 does not break on the clock. | An alliance that never went in comes apart. | `KEY_ALLIANCE`. |
| `EVENT_SCHEDULE` | false | | Events run only in the group's slots, on this machine's clock. False: each duty starts whenever its own switch allows. | Evenings and a weekend afternoon, different nights per linkshell. | The duty switches. Off, nothing here applies. |
| `EVENT_SKIP_CHANCE` | 10 | | Percent. A scheduled night is skipped or moved one day. | Some nights they say there were not enough people. | `EVENT_SCHEDULE`. |
| `EVENT_GATHER_MINUTES` | 30 | | Minutes before the start that the group meets in its home city. | They are in town before the alliance walks. | `EVENT_SCHEDULE`. |
| `HNM_CAMP` | false | | Harem may camp Fafnir, Adamantoise, or Behemoth when that window is open, any hour, one small party. A real player camping or claiming it is left alone. Also: pop tells and drop reservations for the kings (below). | A few of them waiting on a king, and gone if you are there. A tell when a king's window opens and when it pops, if you asked. | `HAREM` and `HAREM_NM`. |
| `KEY_SCHEDULE` | sat 14:00 dynamis; tue 20:00 sky; thu 20:00 sky | | Keystone's week. Day, 24-hour time, and sky, sea, or dynamis, separated by semicolons. | Their Dynamis is Saturday afternoon. | `EVENT_SCHEDULE`. A bad string logs once and this week is used. |
| `JP_SCHEDULE` | sun 08:00 dynamis; wed 08:00 sea; fri 08:00 sky | | Yamato's week. 08:00 server local is a JP evening when the host is US Eastern. | Their nights fall on a JP-friendly hour. | `EVENT_SCHEDULE`. |
| `WINDY_SCHEDULE` | mon 20:00 sky; wed 20:00 dynamis; sat 19:00 sea | | Famiglia's week. | Their nights do not sit on Keystone's. | `EVENT_SCHEDULE`. |
| `HAREM_SCHEDULE` | wed 14:00 nm; fri 20:00 nm; sun 19:00 nm | | Harem hunt nights. `nm` and `hunt` are the same. | Three hunt nights of their own. | `EVENT_SCHEDULE` and `HAREM_NM`. |
| `DYNA_HOURGLASS` | false | | Key bots earn a prismatic hourglass in game: the vial cutscene, then the goblin trade. | A Keystone bot on that errand, spending its own gil. | `KEY_BOTS` and `DYNAMIS` (and `ALLIANCE`, because Dynamis needs it). The wake, when it is on. With `EVENT_SCHEDULE`, a new errand starts only off-night: never during that cohort's meet or run. |
| `DYNA_HOURGLASS_AT_ONCE` | 2 | | How many of those errands may run at once, so a Keystone party is not emptied. | At most this many gone from the parties. | `DYNA_HOURGLASS`. |
| `DYNA_HOURGLASS_COST` | 50000 | | Gil for the hourglass when the server's own price is not loaded. The bot spends its own gil. | They need the gil. They do not get it granted. | `DYNA_HOURGLASS`. |
| `EG_FARM` | false | | One party of six level-75 bots farms Halvung, then Mount Zhayolm, then Aydeewa, and sits a bazaar in Lower Jeuno. Off, none of that runs. | A geared party in those camps, then a bazaar in Jeuno. | Six bots already at 75. Fresh start has none until they level there. |
| `EG_PARTIES` | 1 | | How many such farm parties to form. 0 forms none. More than 3 is treated as 3. | More than one party only if you raise this. | `EG_FARM`. |
| `EG_FARM_MINUTES` | 90 | | Minutes at a camp before Jeuno. 0 means 90. A bag with fewer than 3 free slots also sends them. | They leave camp on a timer, or when the bag is full. | `EG_FARM`. With `EVENT_SCHEDULE` on, a new party forms only Tuesday, Thursday, and Saturday at 20:00, for about three hours. One already out finishes. |

## Fresh start

`FRESH_START` is the house rule in one switch. Bots begin as new players. The pool row is the card: the job, level, and subjob they are aiming at, copied once and capped at 75. The body is a starting job at level 1. The card is not written onto the character.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `FRESH_START` | false | This is the switch | Forces the player way, whatever the other keys say. No creation at the card's level. Catch-up off. No skill cap, no granted spells, no granted Corsair rolls. Camp placement from the card's level is off. The new-player flag stays until the server clears it. | Every bot looks like a new adventurer: starter gear, level 1, a small bag, walking and buying. | The character wipe, run by hand with the map stopped, before you start the map with this on. The settings comments name that script `fresh-start-reset.sql`. Citizens (the lowest character ids) are not in the wipe. Take a backup first. A second run wipes progress made after the first one. The card columns are kept. |
| `GOALS` | false | | The card's ladder: starting job, subjob quest, unlocks, limit breaks, Maat, and the card's jobs. On together with fresh start, think follows that ladder. The planner never teleports and never grants items or experience. On without fresh start, play is not steered. The log still names a goal change (`bots: Name goal old -> new`), and `GOALS_LOG_BOT` still prints that one bot's list. False: the planner does not run. | A bot working toward the job on its card, in order, instead of skipping ahead. | `FRESH_START` if the ladder should steer play. The walks it names still need their own switches, and fresh start forces those on. |

Forced on: `CROWD`, `POOL_ERRANDS`, `HAREM_ERRANDS` (with `HAREM`), `ENDGAME_WAKE`, `SMALL_PURSE`, `NATURAL_MAGIC`, `LIMIT_BREAKS`, `MOVE_MISSIONS`, `MOVE_TOUCH`, `MOVE_WARPS`, `MOVE_SHIPS`, `MOVE_SERVICES`, `MOVE_FREE`, `MOVE_PARTY`, `PLAYER_ITEMS`, `PLAYER_JOBS`, `JOB_UNLOCKS_EX`, `PLAYER_BAGS`, `SUBJOB_QUEST`.

Forced off: `CATCH_UP`.

`AF_QUESTS` stays at its own default. Fresh start does not force it on.

`BLUE_LEARN` stays at its own default (on). It only matters once natural magic is on, which fresh start forces.

`GOALS_LOG_BOT` is in the debug group. Name one bot there when you want the ladder printed at login.

## Scaling

The bot tick runs on the map's main thread, about every 400 milliseconds. The map watchdog ends the process if that thread does not check in for 2 seconds. These switches are how you keep the tick small as the online count grows. Freetail is one map. Leave `MAP_CAP` at 0 until a split is a decision you have actually made.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `MAP_CAP` | 0 | | This process's pool ceiling, citizens included, cohorts not included. 0 on one map leaves `MAX_ONLINE` as the ceiling. While split, each process reads `MAP_CAP_` plus its port when that key is present, and `MAP_CAP` when it is not. One map ignores the port keys. The port is the one in the startup line `bots: map … serves`. A shared file can hold both, for example one key per port. Those port keys are not in the example, so a value set only in the environment does nothing until the key is added to the file. | On a split, each process has its own crowd. On Freetail, nothing, while this stays 0. | A real zone split before you set it above 0. A non-zero cap on one map replaces `MAX_ONLINE`. |
| `ACTIVE_EVERYWHERE` | false | | Test switch. Bots in zones with no real player hunt and fight too, instead of standing idle. It costs tick time. Leave it off on Freetail. | Bots fighting in zones where nobody is watching. | Nothing else. Turn this off first when ticks get slow. |
| `QUIET_ZONES` | false | | A zone with no real player does not build or keep position updates from one bot to another. Chat, party invites, and call for help still arrive. A player who walks in still sees every bot. | Nothing, until you have been in and out. Turning it off, or a player entering, does not restore bot-to-bot updates until a restart or each bot zones again. | Leave it off unless the tick or the zone is spending time on bots who cannot see a player. |
| `PATH_BUDGET_MS` | 0 | | Milliseconds per tick shared by bot navmesh queries in follow, combat, wander, and route walks. 0 is off, and pathing is unchanged. The route search cap (about 8 plans, or about 2 milliseconds) still applies, and while this is on that search counts toward the same budget. | Followers may keep their current path for a step when the budget is spent. They do not freeze. | A starting value of 4 leaves a little time for follow and combat after a route search. Watch `deferred` on the path-budget line. A count that climbs while followers stand still means the budget is too small. |
| `TICK_PROFILE` | false | | Once a minute, the tick line grows a profile of where the time went. Full row is in the debug group. | Nothing in the world. The log gets long. | Turn it on when you are reading a slow tick. Turn it off again after. |

## Freetail: leave the auction house off

`AH_ENABLED` false means no trip and no auction packets. That is the Freetail setting. The rows below are what the names mean if a test server turns them on. Do not turn them on for Freetail. `BOT_FOOD` stays false on Freetail too: no food buy, no eat, and no food grant.

If a table named `freetail_storehouse_prices` has rows, a deposit is paid immediately and a bid is that table's stock price. A missing table uses the player auction book: sale median, listing fee, and the listing caps. `AH_SELL` defaults to true and does nothing until `AH_ENABLED` is on. Turn on `AH_BUY` before any of the buy switches, and turn those on one at a time: materials, then ammo, then gear.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `AH_ENABLED` | false | | Master switch. False: no trip and no packets. | No bots at the auction counter. Leave it false. | Nothing. This is the off switch for the whole group. |
| `AH_SELL` | true | | Bots may list surplus. Does nothing while the master switch is off. | Listings, on a server where the auction house is allowed. | `AH_ENABLED`. |
| `AH_BUY` | false | | Master switch for bids. Off, or the auction house off, sends no bid. | No bot purchases. | `AH_ENABLED`. Turn this on before the three buy switches. |
| `AH_BUY_MATS` | false | | One stack of a wanted material, and only when this bot cannot farm it. | A material purchase. | `AH_BUY`. |
| `AH_BUY_AMMO` | false | | One stack of the planned ammo. With `PLAYER_ITEMS` off, restock grants a stack if the bid misses. With it on, a miss is not granted. | Ammo from the auction house, or none. | `AH_BUY`. |
| `AH_BUY_GEAR` | false | | The next missing piece of the gear plan. With `PLAYER_ITEMS` off, a miss is still granted. With it on, a miss is not. | A gear purchase, or a bot still missing that piece. | `AH_BUY`. |
| `AH_LISTINGS_PER_BOT` | 2 | | Player book: open listings for one character. A storehouse deposit is not a listing. | A bot does not cover the board. | `AH_ENABLED`. |
| `AH_LISTINGS_PER_ITEM` | 3 | | Player book: open bot listings of one item. Singles and stacks are counted apart. | One item is not flooded. | `AH_ENABLED`. |
| `AH_LISTINGS_TOTAL` | 400 | | Player book: open bot listings of every item. Past this, a trip collects and does not post. | The board stays usable. | `AH_ENABLED`. |
| `AH_PLAYER_RESERVE` | 1 | | Left unbought. Player book: real-player listings. Storehouse: stock of that item and form. | Your listing is not bought out from under you. | `AH_BUY`. |
| `AH_TRIPS_PER_MINUTE` | 4 | | How many auction trips may start in a minute. | The counter is not a queue of every bot at once. | `AH_ENABLED`. |
| `AH_TRIP_MINUTES` | 30 | | Rest after a trip, per bot. | A bot does not live at the counter. | `AH_ENABLED`. |
| `AH_KEEP` | 3 | | Held back from listing, for the bot's craft, wanted item, and crystals. | They keep what they are about to use. | `AH_SELL`. |
| `AH_NPC_FACTOR` | 10 | | Player book: list price when there is no sale history, times the vendor sell price, times the quantity. The storehouse uses its own table. | A price on a new item. | `AH_SELL`. |
| `AH_PRICE_FLOOR_MULT` | 1 | | Player book: list floor, times the vendor sell price, times the quantity posted. | They do not list below that. | `AH_SELL`. |
| `AH_PRICE_CEILING_MULT` | 40 | | Player book: ceiling, times the vendor sell price, on the listing. A storehouse bid is the stock price, still inside the budget. | They do not list an absurd price. | `AH_SELL` or `AH_BUY`. |
| `AH_UNDERCUT` | 0 | | Not applied. Listings use the computed price. | No undercutting. | Nothing. Leave it. |
| `AH_MIN_GIL` | 1000 | | Player book: skip the trip under this much gil, because the fee is paid up front. A storehouse deposit has no fee. | A broke bot does not walk to the counter. | `AH_ENABLED`. |
| `AH_GIL_RESERVE` | 10000 | | A bid will not leave the bot under this much gil. | They keep a float. | `AH_BUY`. |
| `AH_BUY_BUDGET` | 50000 | | Gil one trip may spend on bids. | One trip cannot drain them. | `AH_BUY`. |
| `AH_FEE_RESERVE` | 1000 | | Player book: do not list if gil after the fee would sit under this. Not used for a storehouse deposit. | They can still pay the fee and have gil left. | `AH_SELL`. |
| `AH_CENSUS_MINUTES` | 10 | | How often the auction census line is written. | Nothing in the world. A log line on that timer. | `AH_ENABLED` if you want a meaningful count. With it off, the line stays zeros aside from players online. |

## Shards

A shard is an LLM brain that inhabits one bot for a while. The rule code still moves and fights. The shard only picks a goal for that stay. `SHARDS` is the master switch, default false: nothing in this section runs, and `ORB_PILOT` is unchanged. Test server only. It stays off on Freetail.

`RESCUE_SHARDS` (needs `SHARDS`) is the first reason. A rescue attaches to a bot that is stuck on one quest or mission step, tries to get it past that step, then leaves. It does not attach to a bot in a party with a real player, a Sage, a crafter, or a step a switch leaves unbuilt ("not built yet").

The stuck record is fed by the lines that already exist: `quest death guard`, `too hard solo` (mission battlefield, farm, and fight, the subjob farm, and an artifact pop), and `goal blocked`. The same step attaches a rescue after **3** failures or **30** minutes with no progress. At most `SHARD_MAX_ATTACHED` shards are attached at once (default 2) and at most `RESCUE_SHARDS_PER_HOUR` rescues attach in an hour (default 6). Over a limit, one line per bot per hour: `bots: <name> shard refused (rescue: attached cap)` or `hourly cap`. A bot's model calls use `ORB_PILOT_MAX_PER_HOUR`.

Model calls use `ORB_PILOT_MODEL`, or `LLM_MODEL` when that is empty, through the same worker as the orb pilot. HTTP stays off the tick thread. The rule code checks every plan before it runs. A refused plan is one line: `bots: <name> shard refused (<tool>: <why>)`. A refusal that can change (`no player`, `declined today`, `level range`, `no free bot`, `no quest gate`, a bad argument, a camp that is missing, or a player asked in the last 30 minutes) does not remove the tool. The next think checks again. A hard refusal removes the tool for the rest of this attach and names it back once. The shard leaves with `refused` after 3 refusals, or with `no tools` when nothing but `done` is left.

Before each think, a tool that cannot work is left out of the list. The state message says why on an `Unavailable` line: `ask_player_help (no player)`, `(asked lately)`, or `(declined today)` when no real player in the zone or the level band can be asked; `request_grant (UNBLOCK_GRANTS is off)` or `(not a grant this step allows)` when the step has nothing to grant; `level_first (already that level)` when the bot is at the lower of the server cap and its genkai, or `(not the party leader)` / `(stays in town)` when it cannot leave for a camp; `group_with_bots` when `QUEST_GROUPS` is off, there is no gate, the gate is an artifact fact or has expired or the step moved on, this bot is outside the level slack, or the quest-group search would not invite anyone. A `Suggest` line gives the order. On a quest death guard (died N times) that order is `level_first` then `group_with_bots`. `ask_player_help` leads only when a monster blocks the step and a player can actually be asked. An ask that is not on the list does not block the other tools.

If the model returns nothing usable twice in a row, the rule code tries the tools it can run, in order: `level_first` on a death guard, then a party, then a skip; otherwise `skip_step_for_now`, then level, then a party. A fallback that fails (`no camp`, `not the party leader`, `stays in town`, or any other camp refusal) is marked tried for this attach, and the next tool in that order is tried in the same call. `bots: <name> shard falls back to <tool>` is logged only after that tool starts. If none of them start, the shard leaves `refused`.

`bots: <name> shard attaches (rescue: <why>)` and `bots: <name> shard leaves (rescue: <outcome>)` are the only attach and leave lines. A think is one line: `bots: <name> shard thinks (<trigger>: <tool>: <reason>)`. The shard leaves when the step completes (`step done`), when it calls `done`, after 60 minutes (`timeout`), when the bot logs out (`logout`), when a real player joins the party (`with a player`), or when `SHARDS` or `RESCUE_SHARDS` is turned off (`switch off`). Turning them off stops a hunt that shard started. A model call that does not answer within 2 minutes is `bots: <name> shard: no decision (timed out)`, and that reply is not applied.

Rescue tools, checked before they run:

- `ask_player_help`: one tell to an online real player in the same zone or the level band. One ask per player per 30 minutes. A decline, or no answer in 5 minutes, is remembered for the rest of the UTC day. A monster is asked of a player before any other tool, when that tool is on the list. An ask that is hidden does not block the other tools, and a `no player` refusal does not remove it.
- `group_with_bots`: the existing quest-group party (`QUEST_GROUPS`), for a bot that already has a quest gate and is in that gate's level band, and only when that search would invite someone now. A queued invite, or a bot asked in the last 30 minutes, means it would not. An artifact gate, an expired gate, or a step that has moved on means it would not. A `level range` refusal does not remove the tool.
- `level_first`: a hunt camp until the given level, the same camp the orb pilot uses. `until` has to be above the bot and no higher than the level it can actually reach: the lower of the server cap and the bot's genkai (0 counts as 50). The server refuses a level-up at genkai whether or not limit breaks are on. At that cap the tool is not offered. It is also left off when the bot cannot leave for a camp. A lower `until` while the bot can still gain a level is refused and the tool stays listed.
- `skip_step_for_now`: park the step and do the next goal on the card.
- `request_grant`: last resort, only when `UNBLOCK_GRANTS` is on and this step is short a farm drop the grant path can give. A key item or a warp is refused. A bad word on a step with nothing to grant removes the tool. A bad word when the step does have a drop stays listed. Logged `bots: <name> granted <thing> (unblock: shard: <why>)`.
- `done`: leave.

`SHARD_CHRONICLE_DIR` is a Chronicle checkout (empty by default). Only `progress/next/*.lua` is read, as text, never run, and the read happens on the pilot's worker, not on the map tick. A nation mission step (`mission:<nation>:<mission>:<fact>`, nations 0–2) gets that file's walkthrough. Other steps use the card and the stuck lines. Empty means the shard still works from the card and the stuck lines. Nothing from Chronicle is stored in this repository.

Every leave appends one JSON object to `log/bots-shards.jsonl` under the server's log folder. The fields stay in this order: `bot`, `reason`, `step`, `start`, `end`, `calls`, `tools`, `outcome`, `stuck`. `start` and `end` are unix seconds. `tools` and `stuck` are arrays of strings. `reason` is `rescue` for this shard. `tools` lists every tool the model chose, refused ones included, and every fallback the rule code tried. Each entry is one of `name:ok` (the model's tool ran), `name:fallback` (the rule code's tool ran), `name:refused:why` (the model's tool was refused), or `name:fallback-refused:why` (a fallback was refused). For example `ask_player_help:refused:no player` and `level_first:fallback-refused:no camp`. The rule code picks after two unusable replies. That file is what a later learning pass reads.

## Debug

Leave these off in ordinary play. Turn `TICK_PROFILE` on for a few minutes when the tick line looks high, then turn it off.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `TICK_PROFILE` | false | | Once a minute, next to the tick line: milliseconds in idle think, mob walks, pathing, route search, settle, party walks, bot SQL, navmesh queries, and the newer buckets (gear, body, upkeep, and so on). Each number is that slice per tick, averaged over the minute. | Nothing in the world. A long log line. | Read it with the "how to check" section. |
| `FISH_DEBUG` | false | | One log line per cast, hook check, and reel, tagged `fishdbg`. | Nothing in the world. A noisy log. | Someone actually fishing. |
| `GOALS_LOG_BOT` | empty | | That bot's name. At login the log prints `bots: Name goal n/total: goal`. Empty prints nobody. With `GOALS` on and fresh start off, this print is all the planner does. | Nothing in the world. | `GOALS`. Both `GOALS` and `FRESH_START` if the ladder should also steer play. |

## Always on

These run with no switch. You will see them even on a file that only changed `ENABLED`.

### Quest and mission progress

Once a minute each bot's quest log, nation mission log, rank, genkai, and job bits are compared with the previous look. The first look is only a baseline, and so is the first look after a logout or after more than five minutes with no look. Nothing here changes where they walk or what they say.

- `bots: Name quest The Old Lady step 0 -> 1 (progress)` when a quest's progress variable moves. A new accept is `step -1 -> 0 (accepted)`. The parenthetical is the trip they were on (`sandy 1-1 trade`, `The Old Lady`) when that trip is the one that moved, and otherwise `accepted`, `progress`, or `status`.
- `bots: Name mission sandoria 0 step 1 -> 2 (status)` for a nation mission. The number is the mission id the server stores (0 is 1-1). A rank change is `bots: Name mission sandoria rank step 2 -> 3 (rank)`.
- `bots: Name completes The Old Lady (2 h since start)` when a quest, a nation mission, a job unlock (`unlock PLD`, `support job`), or a limit break finishes. The hours are whole hours since this process first saw that quest or mission accepted. Under an hour is `0 h`. A quest that was already accepted at the first look counts from that look. A job unlock counts from that job's unlock quest. The chocobo licence does not start the beastmaster clock.
- `bots: Name goal WAR to 10 -> subjob quest` when the goal ladder's current step changes. With `GOALS` on. The first one is `goal none -> ...`.

The walks these lines describe are still the mission, job, subjob, limit break, Gobbiebag, and chocobo-licence walks. The step is the quest's progress variable, except The Holy Crest (`TheHolyCrest_Event`) and Children of the Rune (`RUN_COTR`). A step that lives only in some other char var, such as a scholar's berry count or a dark knight's `ChaosbringerKills`, is not its own line. A step taken while the quest is not yet accepted, such as the early monument and crest talks, is not its own line either. The accept and the finish still are.

### Rest

Mages do not sit after every cast. Out of a fight they sit at or below `REST_MP_PCT` (30), or on low HP, and they stay down until HP and MP are both full. The party's healer stands early when someone in range is under `REST_HEALER_WAKE_PCT` (50). In a fight, a magic user with no pet out may sit below `REST_FIGHT_MP_PCT` (20) and stands once MP reaches `REST_FIGHT_STAND_PCT` (50), or sooner if a mob targets them, someone needs a heal, or their HP is draining. Everyone else does not sit while the party is fighting.

The log is one line per sit: `bots: Name rests (mp n%)`. Standing is `stands (full)`, `stands (healing Name)`, `stands (leader)`, `stands (mp n%)`, or `stands (targeted)`.

### Dunes party camps

A bot under `SOLO_BELOW` (10) solos in a starter zone. A party is not opened there. At 10, a bot who wants a party walks to that band's gathering spot and invites from there. The gathering town for that band is Selbina, and Valkurm Dunes is the first party camp, but with `PARTY_LOCAL_FIRST` on a party only camps there when the Dunes hold prey it may pull (Valkurm's weakest prey is level 12, so a party averaging 10 or 11 is sent elsewhere or waits in town). After the Dunes the level table moves them on (Qufim and the forests, then the later camps). La Theine, Konschtat, and Tahrongi are solo camps when the Dunes already have a party. They are not where a party starts.

`CAMP_TABLE` false keeps an older camp pick. It does not put the level-10 party back in the starter zone.

### Party spell coordination

One party does not stack the same spell. Dia and Bio share a slot. The six elemental damage-over-time spells share a slot. Protect, Shell, Haste, Refresh, and Regen each have one owner. A living player or trust white mage in the zone owns Protect and Shell when they can cast them. Two cures are not sent at the same person while the first cast is still in the air. Nukes wait until the tank is who the mob is hitting.

A skip looks like `bots: Name skips Dia on Mob (Other has it)`, at most once per half minute for that bot, spell family, and target. `HEALER_MP_RESERVE_PCT` is the MP the healer will not spend on anything but a cure, a -na, or Raise.

### Call for Help

A bot within about 20 yalms of a mob you called for help on will engage, if it is not in a real player's party, not in a cutscene or a battlefield, not already fighting a different living mob, and not hopelessly outmatched. At most three bots answer one mob. They use their normal combat and stop when the mob dies or the caller leaves. They do not lot that kill while the caller is a real player. A bot already walking to a real party leader does not answer.

The log is `bots: Name answers Player's call for help on Mob`.

### Zone-loop drop

Five zone changes in 30 seconds are a loop. The bot is not moved, stands for about 60 seconds, and the log says `bots: Name zone loop (zones) callers`. A second loop within 30 minutes, for a pool bot with no real player in the party, makes that bot leave or disband and stay put for 30 minutes: `bots: Name drops the zone loop for 30 minutes`. Keystone, Yamato, Famiglia, and the Harem are not dropped this way. A party that has a real player in it is not dropped. A bot who is following a real player and loops again within 10 minutes only follows for 30 minutes: `bots: Name follows the leader only for 30 minutes`.

Once an hour the summary is `bots: zone loops: none`, or the busiest caller pairs.

### The crash fix

Logging a bot out used to free the character while the zone still held the pointer. The map could die a moment after `bots: Name logged out`. Logout now marks the character and lets the zone finish. The bot module frees it on a later tick, after the zone has dropped it. You still see the logged-out line. There is no switch to turn this off. Logout is also paced by `LOGOUT_PER_TICK` and `LOGOUT_BUDGET_MS`, whose defaults are the safe ones.

### The performance work

Also always on, also with no switch:

- Prepare runs when the level or the gear changed, not for every bot on every tick. The minute line `bots: prepare` is the count.
- Logins are one bot per `LOGIN_INTERVAL`. The heavy first-login work is not piled onto party forming.
- Who each mob is hitting is looked up once per tick and shared, including by the rest rule.
- Route searches are capped each tick: a handful of new plans, or about 2 milliseconds. `PATH_BUDGET_MS` is the extra cap for follow and combat. The route cap is there either way. The first `MOVE_PLAN_MIN_SLICES` (2) route-search slices of a tick do not wait for `PATH_BUDGET_MS`, so bots in a player's zone can not starve route planning. They still stop at `MOVE_PLAN_MS`, and once the tick's path time reaches `PATH_BUDGET_MS` + `MOVE_PLAN_MS`. The minute line `planner node cost` shows what one settled zone costs, split by phase.
- A position that is not a real number, or that does not fit the character row, is repaired before it is saved.

## How to check it is working

The map process writes `log/map-server.log` in the directory it was started from, unless the start command names another file. The same lines are on the process output. Search for `bots:`.

### A healthy start

Soon after the map is up:

- `bots: map <port> serves <n> zones, owns bots in <m> of them`
- `bots: <n> in the pool, up to <cap> online`
- On a split only: `bots: split mode: <n> map processes share the pool`. Freetail on one map does not print this.
- If a cohort switch is on, a line such as `bots: key bots: 0/<flagged> online, keystone 0 wearing` before anyone has logged in.

`bots: disabled` means `ENABLED` is false.

### Once a minute

`bots: tick <avg> ms average, <worst> ms worst over <n> ticks, <online> bots online`

That average is the number to trust. At about 1,000 bots online, a healthy tick is about 70–100 ms. One measured hour at that count, with walking, ships, citizen visits, and beastmaster solo on, sat around 92 ms, with no crash and no zone loops. A single worst tick of a few hundred milliseconds can happen when many bots log in or path together. Worry when the average stays well above 100 ms at that population, or when the worst tick climbs toward a second and a half. The watchdog is 2 seconds. The logic tick itself is 400 ms.

With `TICK_PROFILE` on, the same line grows a `profile` tail. The numbers are milliseconds of that part per tick over the minute. The largest one is where the time went. `navq` is navmesh queries: milliseconds, and how many queries.

On the same minute, always:

`bots: prepare: <n> runs (<regear> regear, <level> level), <reason> <count>, ...`

A quiet minute is `0 runs (0 regear, 0 level)`. A small `n` is right: bots who dinged, changed job, or found a weapon. A prepare count in the hundreds, every minute, is the old loop and is not healthy.

With `QUIET_ZONES` on, the same minute prints:

`bots: quiet zones: <n> zones, <m> spawn entries dropped`

`n` above 0 means the cut is on. The first minute in a crowded camp is the large `m`, because login had already listed every nearby bot. After that, `m` falls until the next zone-in. The line is absent when the switch is off.

If `PATH_BUDGET_MS` is on, or any query was deferred, the same minute prints `bots: path budget: <queries> queries, <deferred> deferred`.

With `TOWN_LIFE` on, and at least one bot in a mood, the same minute prints `bots: town life: <zone> walk <n>, afk <n>, bazaar <n>; ...`.

### The hourly census

The first hour after the map starts arms the clock and prints nothing for these. From the second hour on, once an hour:

- `bots: zone loops: none` or `bots: zone loops: (shop, starter) 14, ...` (up to five pairs)
- `bots: walk data gaps: none` or `bots: walk data gaps: West Ronfaure -> East Ronfaure 3, ...` (up to ten pairs)
- `bots: rides: <planned> planned, <boarded> boarded`
- `bots: quests: <steps> steps, <completed> completed (last hour); subjob <n>, LB <n>, rank3+ <n>, bag <n>` from counts kept in memory. Steps are quest, mission, and rank moves. Completed is finishes. subjob, LB, and bag are finishes of those kinds (Prelude to Puissance is not a break and is not counted in LB). rank3+ is a nation rank that reached 3 or higher.

Healthy is `zone loops: none`, `walk data gaps: none` or a short list that is not growing every hour, and boarded moving toward planned when anyone is taking a ship. `0 planned, 0 boarded` is healthy when nobody is crossing by boat. A single pair can also log once, `bots: walk data gap A -> B (reason)`, and that pair is not repeated for an hour.

Other hourly lines, only while their switch is on:

- `CROWD`: `bots: crowd San d'Oria: <n> in starter zones (<zone> <n>, <zone> <n>)`, and the same for Bastok and Windurst. The first line is an hour after the switch is first seen.
- `ACTIVITIES` or `CRAFT_SUPPLY`: `bots: craft: <n> picks, <n> started, needs by source: shop <n>, craft <n>, gather <n>, farm <n>, ah <n>, none <n> (last hour)`. With `CRAFT_SUPPLY` off the needs are never planned, so the line is `bots: craft: <n> picks, <n> started (last hour; needs need CRAFT_SUPPLY)`.
- `BST_SOLO`: `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking, fished <n>, cooked <n> in the last hour`
- Split, or `MAP_CAP` above 0: `bots: map <port> cap <cap>: <online> online (<pool> pool, <cohort> cohort, <citizens> citizens)`. This one prints on the first tick, then hourly. One map with `MAP_CAP` at 0 never prints it. Pool plus citizens on that line should stay at or under the cap. Cohorts are outside the cap and still appear in the count.

### Every ten minutes

Not the hourly census, so you do not wait an hour to see them:

- With `ACTIVITIES` on: `bots: free bots: solo … farm … gather … fish … craft … seeking … bazaar … auction … idle …`
- With a cohort switch on: `bots: key bots: <online>/<flagged> online, keystone <wearing> wearing`, and the same shape for `jp bots` / `yamato`, `famiglia bots` / `famiglia`, and `harem bots` / `harem`. A bot who was missing the pearl retries it here.

### Party lines

Search the log for `party` and for the leader's name. These are the lines a healthy party leaves, in the order you will meet them. The ones marked (PLF) need `PARTY_LOCAL_FIRST`.

Once a minute and once an hour:

- `bots: party fights: pulls <n>, kills <n>, parties fighting <n> (partied bots <n>)` every minute.
- `bots: party fights hour: pulls <n>, kills <n>, parties fighting <n>, partied bot-hours <x>, pulls per partied bot-hour <r>, kills per partied bot-hour <r>` once an hour. Pulls per partied bot-hour is the number to watch. The best hour so far was 0.53. Hours where parties spent their time walking ran about 0.17. A rate that drops after a change is the sign the change hurt.
- `bots: party local: invites local <n> far <n>, far refused: ..., head-outs with who's here <n>, can't-reach drops <n>` every minute (PLF). Local invites should far outnumber far ones.

Forming and heading out:

- `<leader>'s party has no healer: recruiting one (none free in the band yet)` or `invites <name> (...) first`. Also `has only a low healer (<job><level>): recruiting a better one`.
- `<leader>'s party holds its head-out: no healer yet (...)`, then `heads out without a healer after <n> min: pulls capped at the average, still recruiting one`.
- `<leader>'s party is full, heading to camp in zone <z> (avg <a>)`, or `heads out with <n> of <m> here (<k> apart follow), camp in zone <z>`, or `heads out early with <n> of <m> here: a player is in zone <z>`.
- `<leader>'s party heads to a new camp in zone <z>`, and `skips camp <zone>: no prey in lv<a>-<b> (floor <f>)` for a camp with nothing the party may pull. `skips camp in zone <z> (unsafe after a wipe, <n> min left)` after a wipe.
- `<leader> drops <member> from the party: can't reach <zone> (...)` or `never reached <zone> (<n> min)`.

On the road (PLF):

- `<leader>'s party waits <n> s before heading out (just arrived on a zone line)`: the landing hold. One line per hold, at most 5 minutes.
- `<leader>'s party has no camp within a head-out's walk (...): picks <zone> beyond it (walk ~<n> min, <h> zone lines, <c> camping, <w> already walking there)`: the nearest camp beyond the 25-minute cap. A small `h` is right. A large `c` or `w` means that nearest camp is already crowded; the pick does not avoid it.
- `<name> takes zone line <tag> toward <zone> with the landing door refused (...)`: the first hop is Valkurm to Konschtat, or the reverse, while the arrival door was refused. `leader` is this bot; `member <name>` names the party leader. `<n> s after zone-in` is the seconds when the plan was made. `no zone-in stamp` means the bot had no entry time, so the door stays refused. An ordinary crossing through those zones does not say this line. A party walk whose first hop leaves Konschtat adds `, Valkurm line dead (from <zone> to <goal>)` on `walks to zone line`: z304 back to Valkurm was dropped. The goal shows whether that walk needed the dead road.
- An idle party line with `camp heading to <zone id>, from <zone id>` is still walking to that camp and has no pull yet. `camp heading to <zone id>, in it` is already in the camp zone and has not reached a camp. `camp none` is a party with no camp target. A heading line does not say `camp none`.
- `<leader>'s party camp walk to <zone> chains on to the same camp (from <zone>)`: a run-out that made progress goes on. Nothing should pick a different far camp in the same second.
- `<leader>'s party camp walk to <zone> ran out its head-out time with progress (hops <a> -> <b>, ...): not counted`, and `<leader> stopped heading out to <zone>`.
- `<leader>'s party camp walk to <zone> walks on 10 min to the spot (...): the head-out ran out on the last leg`.
- `<leader> can't reach the camp point <x>,<z> in <zone>: tries the next one at <x>,<z> (<n> yalms away)` or `...: no other camp point there`.
- You should no longer see Valkurm leaders walking `z2v0 toward Konschtat Highlands` to reach Ghelsba Outpost or Fort Ghelsba.

At camp:

- `party <leader> camps at <zone> for level <n> (...)` and `party <leader> arrived at <zone> (<k>/<n> members, ...)`, then (with `PARTY_GATHER`) `<name> waits for the party (<k>/<n> at camp)` and `<leader>'s party is gathered at camp (<k>/<n> after <s> s)`. `<name> stops waiting for the party (<k>/<n> at camp after <s> s)` means the wait ran out. Since R48 `<s>` should be about 240 or less, not in the thousands.
- `<leader>'s party has no healer: recruiting one / pulls capped at lv<n> (avg <a>, <k> here)`, or `healer is lv<n> <JOB> with a melee tank: pulls capped at lv<n> (avg <a>, <k> here)`. With four or fewer here and a low healer the text ends `4 or fewer here: avg+0`.
- `<leader>'s party (with a player) is told: <line>`: the party chat line a real player's party heard.
- `<leader>'s party: <player> said pull anyway: composition cap off for this camp`.
- `<player> asks about healing (no healer|low healer): <bot> says: <line>`, and `<leader>'s party: <bot> (job <J> lv<n>) steps out for a healer (asked by a player)`.
- `<name> skips <mob> lv<n>: links (<k> beside it; ...)` and, since R49, `<name> skips <mob> lv<n>: aggressive <other> lv<m> beside it (<d> yalms; pulls up to lv<n>)`.
- `<leader>'s party monsters: <mob> lv<n> (<d> from camp, <d> from the next, on <member>); ...` is logged when a pull gets the "more than one monster" wait. It tells you whether the extra mob stood beside the target (a link) or wandered in.
- `<leader>'s party camp clock: <n> min with nothing pulled (last: <reason>): <what it does>` and `camp clock: no move <n> min after it was due: ...` (`PULL_CLOCK_V2`). The first clock line should come at about 6 minutes. On the test server the longest idle time at a camp fell from 72 minutes to about 19.
- `<leader>'s party: no other camp, holding (...)`: the party found nowhere better and stays in town for the 30-minute hold.

Deaths and wipes:

- `<leader>'s party lost <member> to <mob> (family <f>) in zone <z> within 15 min: family unsafe here for this party 30 min`.
- `<leader>'s party wiped at camp in zone <z> (<n> of <m> dead in 3 min, ...): camp unsafe for this party at level <l> and below`, and `wiped in zone <z> over 15 min (...)` for a wipe spread out.
- `<leader>'s party wiped <n> times in zone <z> within 60 min: camp unsafe for this party at level <l> and below for 180 min (wipe guard, ...)` (`WIPE_GUARD`). `<bot> does not head back to <zone>: unsafe after a wipe (<n> min left)` and `<leader>'s party drops its camp in zone <z>: unsafe after a wipe, <n> min left` (R53, any `PARTY_LOCAL_FIRST` party). A leader walking back to a camp that just wiped it should now be rare; report one with its lines.
- Count these per partied bot-hour to compare hours. A party that wipes and is walking back to the same camp is a bug, so report it.

### What a ride looks like

`bots: Name boards the <ship> toward <zone>` when they board. `bots: Name waits for the <ship> toward <zone>` while they stand for it. `bots: Name missed the <ship> (<reason>)` if the window passed. `bots: Name drops the <ride> (<reason>)` if a counted ride is abandoned. `bots: Name lands in <zone>` when a boarded hop arrives. The hourly rides line should show boarded catching up to planned.

## When something goes wrong

Read `log/map-server.log` first. The last `bots:` line is the clue. Then turn off one switch, restart the map, and watch the next tick line and the next hourly census. Do not turn a pile of switches off at once or you will not know which one mattered.

| What you see | Turn off first | Then |
| --- | --- | --- |
| Zone loops. The hourly line is not `none`, or one bot logs `zone loop` over and over. | `MOVE_FREE`, if the callers are shop, starter, prey, fish, craft, bazaar, auction, roam, or gather. `MOVE_PARTY`, if the callers are follow, camp, or recruit. `MOVE_MISSIONS`, if the callers are mission or hourglass. | The bot should already be standing for 60 seconds, and a pool bot on a second loop should log `drops the zone loop for 30 minutes`. Cohorts and a party with a real player are not dropped. `PATH_GUARD` off if the pair is a stuck walk inside one city and that switch is on. |
| Stuck bots. `route failed`, `over the hop cap`, `stuck`, `no progress`, or a citizen `turns back`. | `MOVE_FREE` for a hunt, shop, fish, or craft that fails the same trip all hour. `CITIZEN_TRAVEL` when the stuck names are citizens. `MOVE_MISSIONS` when the label is a mission or the hourglass. | Leave `MOVE_FALLBACK_SECONDS` at 60 so a walk that merely stalls can still warp. Setting it to 0 makes a failed walk stop where it is. A hop-cap failure is not retried every minute. The bot gives that goal up for the hop window. A bot standing idle in an empty zone is the real-players-first rule, not a fault. |
| Slow ticks. The minute average stays well above the 70–100 ms band for your online count, or the worst tick climbs toward 1.5 seconds. | `ACTIVE_EVERYWHERE`, if it is on. It makes empty zones fight, and it is the expensive test switch. | Turn `TICK_PROFILE` on for one minute. If `path` or `navq` is the large number, set `PATH_BUDGET_MS` to 4 (that cap is turning on, not off) and turn `PATH_GUARD` off. If `mob`, `party`, or `activity` is the large number, turn `HUNT` off, then `BOT_PARTIES`. Turn `QUIET_ZONES` on only when many bots share a zone with no player, and remember that turning it off again needs a restart or a zone change before bots see each other. Do not raise `MAX_ONLINE` while the average is climbing. |
| A crash. The map process is gone. | There is no switch for the logout crash. That fix is always on. If the last `bots:` line is `logged out`, lower `LOGOUT_PER_TICK` (try 1) and keep `LOGOUT_BUDGET_MS` at 50 before you start again. | If the last lines are a crowd fight or a path, turn `ACTIVE_EVERYWHERE` off and lower `MAX_ONLINE` before the next start. Copy the last few `bots:` lines and the lines after them out of `log/map-server.log`. A death in the same second as `logged out` is the bug the crash fix was built for. If it is back, those lines are what to keep. |
| Parties idle in town or on the road for a long time. The hourly pulls per partied bot-hour is low. | `MOVE_PARTY` only if the callers in a zone loop are camp or recruit lines. | Read the party lines in order: `no healer`, `skips camp`, `picks ... beyond it`, `stopped heading out`, `can't reach the camp point`. The first one that repeats for one leader is the cause. If `PULL_CLOCK_V2` is off, turn it on (it needs `PARTY_LOCAL_FIRST`) and watch for `camp clock` lines. |
| Party wipes. `wiped at camp` or `lost <member> to <mob>` lines, or a leader walking back to the camp that just killed it. | Nothing yet. Read first. | Check the cap line (`pulls capped at lv<n>`) and whether the party had a healer. A party with no healer or a low healer should show a cap. A wipe mark should keep that party out of that camp for 30 minutes. A party that walks back to the same camp right after a wipe is a bug: keep the log lines. |

Chat going quiet is not a tick problem. Bots still fight. Check that the chat program is running and that `CHAT_ENABLED` is true. `FISH_DEBUG` and `TICK_PROFILE` only add log lines. Turn them off when you are done reading.

## Glossary

**Cohort.** A named roster that parties with itself. The pool column is `key_bot`: 0 ordinary pool, 1 Keystone, 2 Yamato, 3 Famiglia, 4 Vanadiel's Harem. Each of 1–4 has a switch. They do not count toward `MAX_ONLINE`. With Keystone's switch off, those rows are ordinary bots. With Yamato or Famiglia off, those rows stay offline. With the Harem off, those rows return to the pool.

**Card.** The job, level, subjob, and subjob level stored on the pool row (`card_job`, `card_level`, `card_subjob`, `card_sublevel`). Copied once from the row and capped at 75. It is the life the bot is aiming at. With fresh start, the character starts at level 1 and the card is not the body's current level. `GOALS` together with `FRESH_START` is what makes play follow the card.

**Pool.** The `bot_pool` table. Every bot is a row. A row that does not have a character yet gets one on the next start. "Pool bots" means `key_bot` 0, the ordinary crowd, as opposed to a cohort. The pool ceiling while people are on is `MAX_ONLINE`, unless a split has set `MAP_CAP`.

**Citizen.** Townsfolk. The lowest character ids in the pool, as many as `CITIZENS`. They log in first, count toward `MAX_ONLINE`, and stay in one city. They walk, sit, and talk. They do not party or hunt. The fresh-start wipe does not include them.

**Split mode.** More than one map process, each serving some zones, sharing one pool. The log says `bots: split mode: <n> map processes share the pool` and `bots: map <port> serves <n> zones`. A bot who walks onto a zone another process owns is handed across. Freetail on one map is not split: that line is absent, port caps are ignored, and `MAP_CAP` 0 leaves `MAX_ONLINE` in charge. Do not turn a split on from this file alone. The zones have to be assigned to ports first.

**Hop cap.** The longest walk the planner will start, about 30 minutes of zone lines. A longer plan fails with `route failed (…): over the hop cap`. The bot does not search that same goal again until the window has passed. Standing at a dock for a ship is not thrown away just because the wait is long. A walk that makes no progress for `MOVE_FALLBACK_SECONDS` (60) warps or takes one instant hop instead.

**Census.** A summary line on a timer, not one line per bot. The hourly census is zone loops, walk data gaps, and rides, plus the crowd, beastmaster, and map-cap lines when those switches apply. The first hour arms the clock and is quiet. Every ten minutes, while the matching switch is on, you also get the free-bot activity line and the cohort "who is wearing the pearl" line. The word on a log line means "this is the summary," not a new feature.
