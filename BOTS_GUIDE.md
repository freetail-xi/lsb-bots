# Bots guide

For the people who run Freetail. The bots are extra characters on the same server as you. This is what the switches do, what you should see in the log when they are healthy, and what to turn off when they are not.

The list of switches, with these defaults, is `settings/bots.lua.example` in the bots module. The server reads its own `bots.lua`, kept with the other server settings, not inside the module. Copy the example once, edit the copy, and restart the map. Keep that live file private. It can hold a chat key.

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
| `ENABLED` | true | | The module runs. False logs `bots: disabled` and does not log bots in. | No bot characters. | The module listed in the server's module list, and a `bots.lua` in the server settings. |
| `MAX_ONLINE` | 36 | | How many pool bots, citizens included, stay online while a real player is connected. | About this many bots around the world, plus any cohorts you turned on. | A pool larger than this if you want rotation. Cohort counts are extra. |
| `LOGIN_INTERVAL` | 8 | | Seconds between one bot login and the next. | They appear one at a time, not as a crowd on the same tick. | `ENABLED`. |
| `KEEP_ONLINE` | false | | Test servers only. The pool stays logged in when nobody real is on. | Bots still in the world on an empty server. Leave this false on Freetail. | A restart after you change it. |
| `LOGOUT_GRACE` | 180 | | Seconds after the last real player leaves before bots start logging out. | They linger a few minutes, then leave. | `KEEP_ONLINE` false. |
| `LOGOUT_PER_TICK` | 2 | | How many bot logouts run in one tick. Each one saves the character. | A mass logout is a trickle, not a freeze. | The map watchdog is 2 seconds. This pace stays under it. |
| `LOGOUT_BUDGET_MS` | 50 | | Stop logging bots out after this many milliseconds in one tick. The rest wait. | Same trickle. A busy tick does not spend itself on saves. | `LOGOUT_PER_TICK`. |
| `ROTATE_MINUTES` | 20 | | Every this many minutes, one bot who is not in a party logs out and another comes in. 0 turns rotation off. | A face in town changes now and then. Someone in a party is left alone. | A pool larger than `MAX_ONLINE`. |
| `SESSION_MIN` | 20 | | Each login rolls a session at least this many minutes. | A bot you just saw is still around for a while. | `SESSION_MAX`. |
| `SESSION_MAX` | 120 | | The session is at most this many minutes. At the end the bot logs out once it is free. 0 turns sessions off. | A bot finishes a fight, then leaves, and another can take the slot. | `SESSION_MIN`. |
| `CATCH_UP` | true | Forced off | Experience for time offline, once, on the next login after at least an hour away. | A bot who was gone comes back a bit stronger. Fresh start never does this. | The bot was away at least an hour. Fresh start pays nothing. |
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

### Talking

Chat is optional. Bots still play with `CHAT_ENABLED` false. Personalities live on the pool row. A hosted chat service needs its own address and a key. Keep the key in the private settings file.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `CHAT_ENABLED` | true | | Bots answer tells, party chat, and linkshell chat, and they answer say, shout, and yell when someone names them. | They talk. False, they stay quiet. | The chat program named in the settings comments, running on this machine, or a hosted service. |
| `LLM_URL` | local chat service | | Where chat requests are sent. The example points at a program on the same machine. | Nothing by itself. Wrong address, they go quiet. | `CHAT_ENABLED`. |
| `LLM_API_KEY` | empty | | Sent with the request when a hosted service requires one. Empty is right for the local program. | Nothing in the world. | Keep it private. |
| `LLM_MODEL` | empty | | Model name. Hosted services require one. The local program ignores it. | The voice of the replies, when a model is named. | `CHAT_ENABLED`. Yamato can override this with `JP_LLM_MODEL`. |
| `LLM_TIMEOUT` | 30 | | Seconds to wait for a reply. | A slow service means a late answer, then they give up. | `CHAT_ENABLED`. |
| `LLM_THINK_TOKENS` | 0 | | Extra room in the reply for a reasoning model, whose thinking counts against the limit. 0 for ordinary models. | A reasoning model can finish a sentence. Others are unchanged. | `CHAT_ENABLED`. |
| `LLM_ORDERS` | true | | The model reads party chat for requests ("pull", "camp here", "cure me") and picks who does what. The game still checks the plan before anyone acts. False uses keyword matching. | A bot in your party does what you asked, or ignores a request that fails the check. | `CHAT_ENABLED`. |
| `CHAT_PARTY_MINUTES` | 4 | | About this often a bot in your party starts small talk, and sometimes after a fight. 0 turns that off. | Party chat from them, not only answers. | `CHAT_ENABLED`. |
| `CHAT_SHOUT_MINUTES` | 10 | | About this often a bot without a party shouts for one, when real players are in its zone. 0 turns that off. | Looking-for-party shouts. | `CHAT_ENABLED`. |
| `LINKSHELL` | Wanderers | | Half the pool wears this pearl. A tell to one of them asking for a pearl invites you in. Letters only. Empty turns it off. | A Wanderers pearl on many bots, and a pearl if you ask. | `CHAT_ENABLED` for linkshell chat. The shell itself is separate from chat. |
| `CHAT_LINKSHELL_MINUTES` | 6 | | About this often someone in that shell says something, while a real player wears the pearl. 0 turns that off. | Linkshell chatter while you are wearing it. | `LINKSHELL` and `CHAT_ENABLED`. |

## Parties and camps

Under level 10, bots solo in a starter zone and do not form a bot-only party. That part is `SOLO_BELOW`. From level 10, a bot who wants a party walks to the gathering spot for its level band and invites from there. The first party camp is Valkurm Dunes. The Dunes rule itself has no off switch. It is described with the other always-on behaviour.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `CAMP_CHANCE` | 70 | | Percent of logins that start at a camp for the bot's level instead of the pool's home. | Many bots are already at a camp when you arrive. | Fresh start does not place anyone from the card's level, so a stored high level cannot drop a new body into a high camp. |
| `HUNT` | true | | Bots without a party hunt monsters near their level, in zones with real players. | Solo bots fighting nearby. | A real player in the zone, unless `SOLO_ACTIVE` or `CROWD` covers a low-level solo, or `ACTIVE_EVERYWHERE` is on. |
| `BOT_PARTIES` | true | | Unpartied bots in a zone with real players start a party, recruit up to six, and head to a camp. | Bot parties forming and walking out. | `PARTY_LEVEL_SPREAD`. Bots under `SOLO_BELOW` are not recruited into these. |
| `CAMP_TABLE` | true | | Parties camp from the level table and move on as they level. False keeps the older camp pick. | A party in the Dunes in the teens, then later camps as they ding. | The Dunes start still applies. `CAMP_MOVE_CHECK_SECONDS`. |
| `CAMP_MOVE_CHECK_SECONDS` | 60 | | Seconds between "is it time to leave this camp" checks, besides the check right after a kill. | They do not stand on a camp they have outlevelled for long. | `CAMP_TABLE`. |
| `PARTY_LEVEL_SPREAD` | 3 | | Levels. Every member stays within this of the leader's level when the party started. Highest minus lowest is at most twice this. Invites use it. | A party of similar levels. | `BOT_PARTIES`. |
| `PARTY_RECRUIT_MINUTES` | 20 | | A party still short of six after this long disbands, and that leader waits this long before starting another. 0 never disbands. | A short party gives up and tries later. | `BOT_PARTIES`. |
| `SOLO_BELOW` | 10 | | Bots below this level solo in a starting area and are not put in bot-only parties. 0 turns that off. | No full bot party in the starter zones. | `CROWD` and `SOLO_ACTIVE` use this same line. |
| `SOLO_ACTIVE` | true | | Those soloing bots hunt even when no real player is in their zone. False leaves them idle until someone is. | Starter zones have hunting bots before you zone in. | `SOLO_BELOW`. |
| `INVITE_SEEKERS` | true | | A bot party at a camp, or in a fight, tells one seeking player it has room, then invites. A tell of "no invites" stops that until the map is restarted. | A party invite, or a tell that they have room. | `BOT_PARTIES`. Your seek flag. |
| `LEVEL_WINDOW` | 10 | | Levels. The "keep a few bots near players" pass will not send a bot further than this from the player, and logins prefer it. Invites use `PARTY_LEVEL_SPREAD`, not this. | The bots placed in your zone are within about this many levels of you. | `BOTS_PER_PLAYER_ZONE`. |
| `ALLIANCE` | false | | A bot party may join a real player's alliance and stay when that player leaves. False rewrites an alliance invite into a party invite. | You can alliance them. With it off, the invite becomes a normal party invite. | Sky, Sea, Dynamis, and a cohort's own alliance all need this on. |
| `BST_SOLO` | false | | A Beastmaster main at 30 or higher, with the job unlocked, does not seek or join a bot party. It charms a tough mob and fights easier ones, and calls a jug when charm is unsafe. A real player's invite is still accepted. | A beastmaster alone with a pet, not standing in a bot party. | The job unlocked. For a pool card that is Beastmaster, the unlock walk is `PLAYER_JOBS` or fresh start, not this switch. |

`BST_SOLO` is combat behaviour. It sits here because what a player sees is "that job does not join the party."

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
| `FISH_CHANCE` | 10 | | Percent. Same kind of roll as gathering. 0 is off. | A bot fishing. | A rod and bait the bot can use. `SHOPPING` if it has to go buy them. |
| `CRAFT_CHANCE` | 10 | | Percent. Same kind of roll. 0 is off. | A bot walking to a guild. | A recipe it can make. |
| `CRAFT_GUIDE` | false | | Follow the craft guide for this bot's skill. False keeps the older recipe pick. | They synth the next step a player guide would pick. | `CRAFT_CHANCE` or an activity roll that chose craft. |
| `FISH_GUIDE` | false | | Follow the fishing guide for this bot's fishing skill. False keeps the older spot and bait. | They fish where the guide sends that skill. | A rod and bait. |
| `CRAFT_SUPPLY` | false | | On a failed craft, plan one way to get the missing ingredient. False only remembers that it was missing. | They go buy, gather, or farm the missing item. The auction house is one of the plans, and it does not run while `AH_ENABLED` is off. | A craft attempt. Every ten minutes the log can show `bots: craft supply`. |
| `SHOPPING` | false | | A bot short a rod, bait, crystal, or a sold ingredient walks to that NPC and buys it. False leaves fishing, crafting, and the bag clear-out as they are. | Bots in the shop, and a buy message in the log. | Gil above the reserve, unless `SMALL_PURSE` is on. |
| `GIL_WAGE` | false | | Keep one stack of each crystal a soon recipe uses, and sell the rest and the junk to an NPC when the purse cannot pay the next core scroll or bronze cap, harness, or solea. A bot party may send one member between pulls. The purge does not delete a stack a vendor would buy. False leaves selling as it is. Not forced by fresh start. The test server turns this on, with `SHOPPING`. | One log line when a sale finishes: `sells N items for G gil at <vendor>`, with `(bought)` or the stop reason when those apply. Off keeps `sells N items to <vendor> for Ng` and `stops shopping:`. | `SHOPPING`. NPC prices only. `AH_ENABLED` stays false. Bazaars are not this wage. |
| `SHOP_GIL_SHARE` | 30 | | Percent. A buy spends at most this much of the gil the bot is holding. | They do not empty the wallet on one purchase. | Ignored for the one early buy while `SMALL_PURSE` is on. |
| `SHOP_GIL_RESERVE` | 1000 | | Gil left untouched. Below this, the bot does not buy. | A poor bot does not shop. | Treated as 0 while `SMALL_PURSE` is on. |
| `ACTIVITIES` | true | | What a bot does with no party: solo, farm, gather, fish, craft, seek a party, bazaar, or auction, using the weights below. False keeps the older hunt, seek, and in-view gather. | Solo bots with a visible job, not only combat. | The matching chance switches for fish, craft, and gather. Auction weight does nothing while `AH_ENABLED` is off. |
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

## Missions and quests

Nation missions, job unlocks, the subjob quest, limit breaks, and Gobbiebag. Cohort bots walk these when `MISSIONS` is on and that cohort's switch is on. Pool bots walk them when `POOL_ERRANDS` is also on. Fresh start forces the pool walk on. How far a mission goes is still the rank switches below.

With both `FRESH_START` and `GOALS` on, a bot who wants no missions skips them, one who wants some stops after mission 1-3, and one who wants all of them follows the rank switches.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `JOB_CHANGE` | true | | Bots change jobs and level other jobs. False leaves every bot on its pool job, with the subjob level copied from the main. | The same face on a different job a couple of hours later. | `JOB_CHANGE_MINUTES`. With `PLAYER_JOBS` on, a locked job is a quest, not a free unlock. |
| `JOB_CHANGE_MINUTES` | 120 | | Minutes of play between changes. 0 does not wait. | Job changes are rare. | `JOB_CHANGE`. |
| `JOB_LEVEL_SUB_CHANCE` | 30 | | Percent. On a login or a town stop, chance to level the support job when it is under half the home job. | A bot working on a second job. | `JOB_CHANGE`. |
| `JOB_LEVEL_EXTRA_CHANCE` | 15 | | Percent. On a login or a town stop, chance to play an extra job. | An occasional third job. | `JOB_CHANGE`. |
| `JOB_NEVER_CHANGE_SHARE` | 25 | | Percent of bots who never leave their home job. They still take their support job as a sub once they are 18. | Some bots are always the job you first saw. | The sub at 18 needs `SUBJOB_QUEST` when that is on, which fresh start forces. |
| `PLAYER_JOBS` | false | Forced on | On: a job is unlocked by its quest. Off: a job change unlocks it at level 1. | They do the job quest before they wear the job. | The quest's items from vendors, drops, or other quests. Not from a grant, and not from the auction house on Freetail. |
| `SUBJOB_QUEST` | false | Forced on | Support jobs come from one quest, never both. Windurst walks The Old Lady (Vera, in Mhaura). San d'Oria and Bastok walk Elder Memories (Isacio, in Selbina). A party that has started one stays on that one. Off, prepare can still grant the subjob unlock when `JOB_CHANGE` is off. | A bot old enough for a subjob, walking to Mhaura or Selbina, with no sub until the quest is done. | Level 18. `MOVE_MISSIONS` walks the zone lines when that is on. |
| `JOB_UNLOCKS_EX` | false | Forced on | Blue mage, corsair, puppetmaster, dancer, scholar, geomancer, and rune fencer. On: the boarding permit, the cavernous maw, and Adoulin entry, then that job's quest. Off: those seven have no unlock quest. | They do the expansion errand before the job. A job whose expansion is disabled never starts. | `PLAYER_JOBS` or fresh start. This switch does not change the server's expansion flags. |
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
| `GOALS` | false | | The card's ladder: starting job, subjob quest, unlocks, limit breaks, Maat, and the card's jobs. On together with fresh start, think follows that ladder. The planner never teleports and never grants items or experience. On without fresh start, the only effect is the login line for `GOALS_LOG_BOT`. False: the planner does not run. | A bot working toward the job on its card, in order, instead of skipping ahead. | `FRESH_START` if the ladder should steer play. The walks it names still need their own switches, and fresh start forces those on. |

Forced on: `CROWD`, `POOL_ERRANDS`, `ENDGAME_WAKE`, `SMALL_PURSE`, `NATURAL_MAGIC`, `LIMIT_BREAKS`, `MOVE_MISSIONS`, `MOVE_TOUCH`, `MOVE_WARPS`, `MOVE_SHIPS`, `MOVE_SERVICES`, `MOVE_FREE`, `MOVE_PARTY`, `PLAYER_ITEMS`, `PLAYER_JOBS`, `JOB_UNLOCKS_EX`, `PLAYER_BAGS`, `SUBJOB_QUEST`.

Forced off: `CATCH_UP`.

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

`AH_ENABLED` false means no trip and no auction packets. That is the Freetail setting. The rows below are what the names mean if a test server turns them on. Do not turn them on for Freetail.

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

## Debug

Leave these off in ordinary play. Turn `TICK_PROFILE` on for a few minutes when the tick line looks high, then turn it off.

| Switch | Default | Fresh start | What it does | What a player notices | What it needs |
| --- | --- | --- | --- | --- | --- |
| `TICK_PROFILE` | false | | Once a minute, next to the tick line: milliseconds in idle think, mob walks, pathing, route search, settle, party walks, bot SQL, navmesh queries, and the newer buckets (gear, body, upkeep, and so on). Each number is that slice per tick, averaged over the minute. | Nothing in the world. A long log line. | Read it with the "how to check" section. |
| `FISH_DEBUG` | false | | One log line per cast, hook check, and reel, tagged `fishdbg`. | Nothing in the world. A noisy log. | Someone actually fishing. |
| `GOALS_LOG_BOT` | empty | | That bot's name. At login the log prints `bots: Name goal n/total: goal`. Empty prints nobody. With `GOALS` on and fresh start off, this print is all the planner does. | Nothing in the world. | `GOALS`. Both `GOALS` and `FRESH_START` if the ladder should also steer play. |

## Always on

These run with no switch. You will see them even on a file that only changed `ENABLED`.

### Rest

Mages do not sit after every cast. Out of a fight they sit at or below `REST_MP_PCT` (30), or on low HP, and they stay down until HP and MP are both full. The party's healer stands early when someone in range is under `REST_HEALER_WAKE_PCT` (50). In a fight, a magic user with no pet out may sit below `REST_FIGHT_MP_PCT` (20) and stands once MP reaches `REST_FIGHT_STAND_PCT` (50), or sooner if a mob targets them, someone needs a heal, or their HP is draining. Everyone else does not sit while the party is fighting.

The log is one line per sit: `bots: Name rests (mp n%)`. Standing is `stands (full)`, `stands (healing Name)`, `stands (leader)`, `stands (mp n%)`, or `stands (targeted)`.

### Dunes party camps

A bot under `SOLO_BELOW` (10) solos in a starter zone. A party is not opened there. At 10, a bot who wants a party walks to that band's gathering spot and invites from there. The first party camp is Valkurm Dunes, about levels 10 to 18. The gathering town for that band is Selbina. After the Dunes the level table moves them on (Qufim and the forests, then the later camps). La Theine, Konschtat, and Tahrongi are solo camps when the Dunes already have a party. They are not where a party starts.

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

The first hour after the map starts arms the clock and prints nothing for these three. From the second hour on, once an hour:

- `bots: zone loops: none` or `bots: zone loops: (shop, starter) 14, ...` (up to five pairs)
- `bots: walk data gaps: none` or `bots: walk data gaps: West Ronfaure -> East Ronfaure 3, ...` (up to ten pairs)
- `bots: rides: <planned> planned, <boarded> boarded`

Healthy is `zone loops: none`, `walk data gaps: none` or a short list that is not growing every hour, and boarded moving toward planned when anyone is taking a ship. `0 planned, 0 boarded` is healthy when nobody is crossing by boat. A single pair can also log once, `bots: walk data gap A -> B (reason)`, and that pair is not repeated for an hour.

Other hourly lines, only while their switch is on:

- `CROWD`: `bots: crowd San d'Oria: <n> in starter zones (<zone> <n>, <zone> <n>)`, and the same for Bastok and Windurst. The first line is an hour after the switch is first seen.
- `BST_SOLO`: `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking, fished <n>, cooked <n> in the last hour`
- Split, or `MAP_CAP` above 0: `bots: map <port> cap <cap>: <online> online (<pool> pool, <cohort> cohort, <citizens> citizens)`. This one prints on the first tick, then hourly. One map with `MAP_CAP` at 0 never prints it. Pool plus citizens on that line should stay at or under the cap. Cohorts are outside the cap and still appear in the count.

### Every ten minutes

Not the hourly census, so you do not wait an hour to see them:

- With `ACTIVITIES` on: `bots: free bots: solo … farm … gather … fish … craft … seeking … bazaar … auction … idle …`
- With a cohort switch on: `bots: key bots: <online>/<flagged> online, keystone <wearing> wearing`, and the same shape for `jp bots` / `yamato`, `famiglia bots` / `famiglia`, and `harem bots` / `harem`. A bot who was missing the pearl retries it here.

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

Chat going quiet is not a tick problem. Bots still fight. Check that the chat program is running and that `CHAT_ENABLED` is true. `FISH_DEBUG` and `TICK_PROFILE` only add log lines. Turn them off when you are done reading.

## Glossary

**Cohort.** A named roster that parties with itself. The pool column is `key_bot`: 0 ordinary pool, 1 Keystone, 2 Yamato, 3 Famiglia, 4 Vanadiel's Harem. Each of 1–4 has a switch. They do not count toward `MAX_ONLINE`. With Keystone's switch off, those rows are ordinary bots. With Yamato or Famiglia off, those rows stay offline. With the Harem off, those rows return to the pool.

**Card.** The job, level, subjob, and subjob level stored on the pool row (`card_job`, `card_level`, `card_subjob`, `card_sublevel`). Copied once from the row and capped at 75. It is the life the bot is aiming at. With fresh start, the character starts at level 1 and the card is not the body's current level. `GOALS` together with `FRESH_START` is what makes play follow the card.

**Pool.** The `bot_pool` table. Every bot is a row. A row that does not have a character yet gets one on the next start. "Pool bots" means `key_bot` 0, the ordinary crowd, as opposed to a cohort. The pool ceiling while people are on is `MAX_ONLINE`, unless a split has set `MAP_CAP`.

**Citizen.** Townsfolk. The lowest character ids in the pool, as many as `CITIZENS`. They log in first, count toward `MAX_ONLINE`, and stay in one city. They walk, sit, and talk. They do not party or hunt. The fresh-start wipe does not include them.

**Split mode.** More than one map process, each serving some zones, sharing one pool. The log says `bots: split mode: <n> map processes share the pool` and `bots: map <port> serves <n> zones`. A bot who walks onto a zone another process owns is handed across. Freetail on one map is not split: that line is absent, port caps are ignored, and `MAP_CAP` 0 leaves `MAX_ONLINE` in charge. Do not turn a split on from this file alone. The zones have to be assigned to ports first.

**Hop cap.** The longest walk the planner will start, about 30 minutes of zone lines. A longer plan fails with `route failed (…): over the hop cap`. The bot does not search that same goal again until the window has passed. Standing at a dock for a ship is not thrown away just because the wait is long. A walk that makes no progress for `MOVE_FALLBACK_SECONDS` (60) warps or takes one instant hop instead.

**Census.** A summary line on a timer, not one line per bot. The hourly census is zone loops, walk data gaps, and rides, plus the crowd, beastmaster, and map-cap lines when those switches apply. The first hour arms the clock and is quiet. Every ten minutes, while the matching switch is on, you also get the free-bot activity line and the cohort "who is wearing the pearl" line. The word on a log line means "this is the summary," not a new feature.
