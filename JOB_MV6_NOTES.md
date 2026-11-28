# Job MV6 notes

Stage 6 only. With `MOVE_SERVICES` on, a walk that is already using the planner may rent a chocobo or pay an outpost teleporter the bot has unlocked. The switch defaults to false (`settings/bots.lua.example:267`, `bots.h:1255-1258`). `FRESH_START` forces it on (`settings/bots.lua.example:35`). It does not need `MOVE_MISSIONS`. A `MOVE_FREE` walk can use these edges. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

Off, `considerServices` is not called (`bot_route.cpp:1011-1014`) and the licence and supply hooks return immediately. The walk is the one from stage 1 or stage 5.

## What changed

- `bots.h:1255-1258` reads `MOVE_SERVICES`.
- `bot_route.h:75-89` is the event option, the two want flags, and the supply walk.
- `bot_route.cpp:4620` is the stable table, from `rental_chocobo.lua` and one renter script per row. A race-day renter is skipped (`chocobo_riding_game.lua`: `VanadielTime() / 3456 % 3`, and `[ChocoGame]NextEntryTime` 0). The plan price is `getPrice` with sales at 0. The script still charges its own price when the event finishes. Past stables spend allied notes. That cost is not added to the gil total.
- `bot_route.cpp:4827` `hasOutpostBit`. The bit is `teleport.outpostSandy/Bastok/Windy` shifted by `region + 5`, or `main.UNLOCK_OUTPOST_WARPS` 1 (through Elshimo Uplands) or 2 (every region). No bit, no edge. The fee is the conquest table, times 3 when another nation owns the region. Level is that table's level.
- One chocobo and one outpost per chain. A stay-stable rental does not change zone: the outgoing line is priced as rent-then-ride, and `chainOf` inserts the rental hop in front of that line. A city rental is a link. The script `setPos` is the zone change. A mounted line is not offered into a zone without `ZoneMisc::Mount` (`bot_route.cpp:5028`). The ride clock is 15 minutes under 20, else 30 plus `Mod::CHOCOBO_RIDING_TIME`. Speed is `map.MOUNT_SPEED` times mount move. The hop cap still applies (`bot_route.cpp:6017-6019`). A ship wait is still the only edge that ignores it.
- `bot_ai.cpp:13105-13108` answers the rental with option 0, the teleporter with `region + 5`, and a supply event with the option the overseer script reads. This is before `missionFinish`, which would otherwise send 0.
- `bot_ai.cpp:14172-14179` runs the licence quest, then the supply run, before job unlock.

The licence is Chocobo's Wounds. `onChocoboLicence` (`bot_mission.cpp:8008`) logs when the key item appears. It does not call `addKeyItem`. The quest script grants it on the last feed. `jobUnlock` (`bot_mission.cpp:5725`) takes `licenceOnly` so the quest runs when `PLAYER_JOBS` is off. That path only walks quest 4 steps whose names start with `wounds`. It does not set `jobWant`, so it does not continue into Save My Son. The 45 second feed is a stand in Upper Jeuno (`bot_mission.cpp:8031`): once the bot is within 6 yalms of the chocobo, the pathfind is cleared and the tick only compares `Quest[3][4]Timer`.

An outpost the route wanted, and this nation owns, is unlocked the player way. `routeSupply` (`bot_route.cpp:5807`) walks to the city overseer (option `65541 + region`) and then to that nation's outpost guard (option 2). The script calls `addTeleport`. This file does not. A key item already in hand is delivered first, including one for a different region. The want stays until the bit this route asked for is set. A nation trip is not interrupted. A failed talk clears the want for 10 minutes.

## Log lines

- `bots: <name> rents a chocobo at <zone>` (`bot_route.cpp:5396`). `<zone>` is the stable's zone.
- `bots: <name> dismounts (<reason>)` (`bot_route.cpp:5252`). The reason is `expired`, `arrived`, or `no mount zone`. The packet is `GP_CLI_COMMAND_ACTION` Dismount (`bot_route.cpp:6256` for the no-mount line).
- `bots: <name> takes the <outpost> teleporter` (`bot_route.cpp:5402`). `<outpost>` is the region name, such as Ronfaure.
- `bots: <name> earns a chocobo licence` (`bot_mission.cpp:8008`).

## How to test one caller

`MOVE_SERVICES` on, and either `MOVE_MISSIONS` or `MOVE_FREE` on. The other stage's switch can stay off. One bot. Ddd stays logged in.

- **Rent.** The bot holds the chocobo licence, is level 15 or more, and is in Southern San d'Oria. The goal is West Ronfaure (a fish in the water there, or a mission step there). The pass is `bots: <name> rents a chocobo at Southern San d'Oria`. They land in West Ronfaure. `rental_chocobo.lua` sends them to `-134.940, -62.500, 270.874`. A zone change with no rent line is not this stage.
- **No mount line.** The same bot, still mounted, is not walked into a zone without the Mount flag. The line is refused and the log is `dismounts (no mount zone)` before the cross. A San d'Oria bot with no airship pass still stands off the airship boundary and does not enter zone 223. That check is the ship stage.
- **No outpost bit.** The bot has no outpost teleport bit and `UNLOCK_OUTPOST_WARPS` is 0. A goal behind an outpost does not log `takes the <outpost> teleporter`. They walk, or the route fails closed. They do not pay the teleporter.
- **Licence.** Level 20 or more, no licence, no gladiatorial writ, not in a party with a real player. A route that would be shorter on a chocobo logs nothing until the quest is done, then `earns a chocobo licence`. Six feeds, each after `Quest[3][4]Timer` (45 seconds, standing at the chocobo in Upper Jeuno). That is longer than the log test below.
- **Key off.** `MOVE_SERVICES` false. The same walks do not rent, do not take a teleporter, and do not start the licence quest.

## Not confirmed

- This tree was not compiled, and the client was not launched.
- The plan uses sales of 0. A stable that has sold since the zone started charges more than the plan. The script then refuses the rent, the hop is dropped, and that stable is left alone for 10 minutes.
- Windurst Woods renter comments share one position. The walk uses the live NPC position.
- The feed quest was not timed. The short test below is the rent line only.

## Review fixes

- Ronfaure supplies (`bot_route.cpp` `routeSupply`): fixed. Region 0 is held when the Ronfaure supplies key item is in hand, so the bot walks to the outpost guard. The server only throws away supplies for a region above 0, so Ronfaure is delivered even after the fresh time.
- Licence trip left open (`bot_mission.cpp` `onChocoboLicence`): fixed. When the licence is held or Chocobo's Wounds is complete, a job trip whose fact is a wounds step is dropped.
- Stale mount flag (`bot_route.cpp` `relaxNode`): fixed. Accepting a label clears `mounted`, `mountEpoch`, and `mountCap`. `markMount` sets them again only for the label that was kept.
- Mount slower than walking (`bot_route.cpp` `mountYalms`): not a bug. A mounted `GetSpeed` is `MOUNT_SPEED / 2`, and `BotPathOwner` doubles that, so the ride is `MOUNT_SPEED / 17` yalms per second. `mountYalms` already uses that. At the default `MOUNT_SPEED` of 80 that is slower than running (`BASE_SPEED` 50 doubled), so a stay-stable rent-then-ride loses to walking the same line. A city rental is a teleport and can still win.
- Licence takes over other work (`bot_mission.cpp` `onChocoboLicence`): fixed. A citizen, a bag errand, or an open trip that is not a wounds step is left alone. A wounds trip a citizen or bag errand already opened is dropped.
- Walks that never give up (`bot_route.cpp` `walkSupplyNpc`, `bot_mission.cpp` feed stand, `bot_route.cpp` no-mount line): fixed. A supply walk calls `failSupply` when `guardWalk` stops or the bot stops gaining ground. The licence feed does the same and then waits 10 minutes. A no-mount line resends Dismount after 5 seconds and replans if the bot is still mounted when the fallback time is up.
- Allied notes (`bot_route.cpp` `canAffordChoco`): fixed. A past stable compares notes with the rental price only. The notes are read once in `beginSearch`, and only while `MOVE_SERVICES` is on.
- Gil before a warp (`bot_route.cpp` `offerWarp`): fixed. The label keeps `search.gil[fromNode] + link.gil`, the same sum `offerSame` already used.
- `MOVE_SERVICES` off (`bot_route.cpp` `relaxLine`, `dismountOnce`): fixed. Dismount packets and mounted line prices stay behind the switch. A bot already on a rental is still refused a no-mount line, and the walk replans instead of standing on it.
- Stale supply option (`bot_mission.cpp` `onOutpostSupply`, `bot_route.cpp` `routeServiceOption`): fixed. Giving up the tick clears the armed supply event. The option is returned only when the event target is that NPC.
