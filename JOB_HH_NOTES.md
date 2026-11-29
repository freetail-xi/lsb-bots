# Job HH notes

A real player's shout for help was classified as optional chat and dropped. The farm index never listed a notorious monster, so Emperor Hairpin stayed "no drop". `HUNT_HELP` (default false) turns a help request into a small party that walks to the camp. The drop-index change has no switch.

## Request parser

Lines are folded first: lower case, underscores and runs of space become one space, punctuation other than `'` is removed. Matching is plain text. The chat model is only the fallback, and a fallback does not take the line off `bot.heard`.

A line is a hunt ask when it contains one of (`bot_hunthelp.cpp:144`):

- help farm, help me farm, help with, help me with
- help killing, help kill, help me kill, help on
- need help, lf help, lfh, looking for help
- anyone help, somebody help, someone help, anybody help

It is not a hunt (`bot_hunthelp.cpp:156`) when it says "help me find" or "help find", or when it says "guild" and does not also say kill or farm. "help me find the guild" stays chat.

Examples:

| Line | Result |
| --- | --- |
| help farm Valkurm Emperor | Valkurm Emperor, zone 103, lottery, placeholders Damselfly |
| anyone help with Leaping Lizzy? | Leaping Lizzy (the `?` is stripped) |
| need help killing Golden Bat | Golden Bat |
| lf help NM | the notorious monster in the speaker's zone; one NM in the zone is enough, otherwise the nearest one that is up |
| help me find the guild | not a hunt, line left for chat |

The target is the longest Harem NM name contained in the line (`bot_hunthelp.cpp:280`). "this", "nm", "the nm", or "notorious" with no name uses the speaker's battle target when that mob is notorious, otherwise the NM in their zone (`bot_hunthelp.cpp:181`). Levels come from the loaded mob when the zone is up, otherwise from the Harem table. A lottery is Harem kind 0 or a spawn-slot entry with `spawnChance > 0`.

If the line is an ask and no name resolves, one bot posts it to the chat model (`askHuntParse` in `bot_chat.cpp`). The model must answer with only the monster's name, or NONE. NONE, an empty reply, or HTTP failure does nothing, and the original line stays in chat.

Thanks, from the player being helped, on say, shout, yell, party, or tell (`bot_hunthelp.cpp:169`): thank you, thanks, ty, done, all done, that's it, we're good, goodbye, bye. The lead says goodbye and the helpers leave that party.

`noteHuntChat` runs at the start of `handleChat` (`bot_chat.cpp:1635`), before the `CHAT_ENABLED` return, so a help shout works with chat off. A pattern hit is removed from every bot's `heard`, so `respond` does not also treat it as optional chat.

## Who is picked

A hunt member is a Harem bot while `HAREM` is on, or a Keystone, Yamato, or Famiglia bot whose event is not happening now (`bot_hunthelp.cpp:214`). "Now" is standing in a sky, sea, or Dynamis zone, a battlefield, or a cutscene. The event schedule from job ES can replace that test later. This tree does not read that clock. Citizens and bots who are logging out are not members.

Free means: alive (`PAI` checked first), not zoning, status normal, not in a cutscene or a battlefield, not in an event zone, not on a mission or an hourglass trip, not already in a real player's party, not engaged, and a useful level. Useful is level at least the NM's minimum, or, for a lottery, inside the Harem band (`bot_hunthelp.cpp:482`).

A say is answered by bots who heard it. A shout or yell also takes a hunt member in a neighbouring zone (`zoneReach` hops == 1, cached). A tell takes the bot who was told, plus others in the player's zone or the NM's zone. Same zone first, then Harem, then the level closest to the NM. One to three. A player who already has helpers is not given more; a different NM name retargets the ones already coming. If nobody fits, one hunt member in the zone (or one who heard the line) says "sorry, no one around" once per player and text.

The lead speaks once. If the player has no party and has not refused invites: "I can help with {name}, inviting you". Otherwise: "I can help with {name}, on my way". A say in the same zone is `/say`. Anything else is a tell. The others come quietly.

## What they do

State is a map keyed by character id (`bot_hunthelp.cpp`), not a field on `Bot`. Each tick `huntHelpSteer` (`bot_ai.cpp:14992`) looks the player and the mobs up by id.

They drop a fishing, crafting, gathering, shop, or auction trip once (`pauseForHunt`, `bot_ai.cpp:16415`) and leave a bot-only party before inviting, so the player is not pulled into a full bot party. If the player already has a party, nobody invites them; the existing invite-accept path joins when the player invites. A full party gets one "your party is full" from the lead, then that helper stops. The lead invites the other helpers after the player has joined.

They walk with `routeToZone` / `walkTo` under the label "hunt help". There is no `travel()`. At the camp they fight only once they are in the player's party and the player is within 40 yalms, and only a placeholder or the NM that another real player is not already camping. Claim, an active fight, or standing inside `PLAYER_LEEWAY` (at least 15) counts as camping. The caller's party does not.

While the player is in the treasure pool, one unanswered slot is passed per tick and nothing is lotted (`passHuntLoot`, `bot_ai.cpp:15001`, and the lot branch in `passLoot` at `bot_ai.cpp:9834`), even when `LOOT_PASS` is off.

They stay until thanks, the player leaves the party, or 90 minutes. The lead says goodbye and `leaveParty` removes only that bot. A party that already holds some other real player is not left. `HUNT_HELP` off ends the same way.

Hooks in `think`, each a function call or one condition:

- Band leave skips a helper (`bot_ai.cpp:14319`). Without it, a mixed-level bot party drops them before they reach the player.
- `ownMove` is false while helping (`bot_ai.cpp:14994`), so a camp walk does not take the tick.
- The idle stand and the walk home return while helping (`bot_ai.cpp:15095`, `bot_ai.cpp:16119`).

`askSeekers`, camp bands, Harem fight, and the event schedule are untouched.

## Drop index

`farmIndex` kept a mob only when `m_Type == Normal`, it was not a pet, and `m_SpawnPoint` was not (0, 0) (`bot_ai.cpp` before this change, the filter now at `bot_ai.cpp:5523`). Valkurm Emperor is `MobType::Notorious` and a region lottery: the spawn stays (0, 0) until it pops, and the hairpin is on the NM, not on the Damselfly placeholder. `spawnFits` also requires the mob's level inside the bot's solo window, so a level 75 never matched a level 29 mob. Geoffroy's log line followed from both.

The index now keeps notorious mobs (`bot_ai.cpp:5533`). Event, fished, and battlefield mobs are still skipped. Drops are read from `dropList()`, which is the list after the era module has replaced `empress_hairpin` with `emperor_hairpin` (item 12486). Each row stores the NM, its zone, and a real position: the NM's spawn when it has one, and each spawn-slot sibling that has one. The Damselfly placeholder is that sibling. A second row at the same spot carries the NM's name so the camp matches the pop. A Harem name match stores the band. Lottery is Harem kind 0 or `spawnChance > 0`.

`nmLevelOk` (`bot_ai.cpp:5479`) is true when the bot's level is at least the NM's minimum, or the NM is a lottery and the level sits in the band. `canFarmItem` (`bot_ai.cpp:9891`) returns true for those rows even when a real player is standing there, so the "no drop" log stops. `pickFarmPlace` (`bot_ai.cpp:5822`) skips a spot a real player is already on. If every such spot is taken, the farm does not start and `takeItem` returns Later. `runFarm` (`bot_ai.cpp:7570`) matches the NM and placeholder names without the solo level window, will not pull a mob `leaveForPlayers` is holding, waits on an empty lottery spot, and stops with "player camping" when every mob in range is a real player's.

A bot who wants the item may camp it. A real player already there means Later, not a second claim.

## Switch

`settings/bots.lua.example:255` sets `HUNT_HELP = false`. `BOTS_GUIDE.md:241` documents it. The server reads `settings/bots.lua`, not the example, so the test server has to copy the line. False leaves the shout as chat. The drop index does not read the switch.

## Test

Not run in the client. With `HUNT_HELP` true and a Harem (or other city-group) member of level 29 or higher online in Valkurm Dunes: a real player there shouts "help farm Valkurm Emperor". That member tells back "I can help with Valkurm Emperor, inviting you", invites, walks to a Damselfly placeholder, and fights it once the player is in the party and nearby. The Emperor, when it pops, is the same camp. The player is in the pool, so the bot passes and does not lot. The placeholder family in the Harem table and in `mobs.yaml` is Damselfly, not Crawler. The era module is what puts Emperor Hairpin on the live drop list.

## Self-review

The first build failed in `passHuntLoot`: `xi::items::lookup` lives in `map/utils/itemutils.h`. The include is that header now.

Bugbot, on the uncommitted diff:

- A model answer called `startHelp` with an empty heard list, so a `/say` never picked anyone. The pending row now keeps who heard the line.
- The model text was matched in its original case against folded names. It is folded before the parse.

Bot-reviewer:

- The ordinary invite list drops a name wider than `PARTY_LEVEL_SPREAD`, so a level 75 never invited a level 35. Hunt help sends `invite()` itself and tries again every 15 seconds until the player is in the party or has refused invites.
- A helper who logged out stayed in the help map, and a later shout only retargeted that row. Rows whose character is offline are dropped when chat is read.
- The word "done" or "bye" inside a longer line ended the hunt. Dismissal is the thanks phrases, or a line that is only done, bye, goodbye, stop, ty, or thanks.
- "ose" matched inside "those" and "close". NM and zone names match on word boundaries.
- A blocked camp was still walked up to 25 yalms. A real player within `PLAYER_LEEWAY` now makes the helper step back outside that ring and not pull.
- A failed zone walk logged and searched again every tick. A failure waits 60 seconds.
- `GetCharByName` ran once per bot per shout. Lines are grouped first and each speaker is resolved once.

## Review fixes (Claude, 2026-11-29; Grok was cut off by the Cursor limit)
- **Build:** the module-wide `invite` declaration clashed with the file-local one. Callers outside `bot_ai.cpp` now use `inviteChar`.
- **Drop index:** only an NM that spawns on its own is indexed, meaning a placeholder lottery or a respawn timer. Quest and ??? force-pops are left out, so farms don't wait for a pop that never comes.
- **Mission farms:** mission errands (`missionFarmSpot`, `farmSpotPrefer`) skip NM and placeholder rows. Those belong to the NM camp code, with its level check and real-player check.
- **The parser:**
  - "this" alone is no longer an NM request ("help with this quest"). "this one", "kill this" and "farm this" still are, and so are "nm" and "notorious".
  - "thanks" anywhere in a line ends the help ("ok thanks", "thanks guys", "thx", "ty all").
- **Helpers:** they all come from one city group, because a pool bot declines a party invite from another group's bot.
- **Camping:** helpers camp the placeholder nearest the player. The NM always takes priority.
- **Model parse:** hunt parses use their own stamp range, so they can't collide with chat stamps and be dropped.

## Not done yet
- `FOLLOWUP_HH.md`: placeholders from each NM's `phList`, the Valkurm Emperor spawn-point sweep, camp cycling, and the Emperor or Empress Hairpin check.
- The model fallback only resolves names in the Harem NM table. Anything else gets no reply.
- The in-client test.
