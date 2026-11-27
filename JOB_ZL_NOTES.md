# Job ZL notes

The 2026-11-27 run (build d816675, MISSIONS, KEY_BOTS, JP_BOTS, ALLIANCE, KEY_ALLIANCE on, MOVE_MISSIONS off). This tree was not compiled. The client was not launched. `settings/bots.lua` was not edited.

## Rule

The mission trip is the only owner of an instant zone move while it is set. Follow, a camp head-out, the party gather, an alliance follow, a wipe return, and the login relocation all call `travel()`. That function now returns without moving when this bot has a trip, unless the caller is the trip itself (`"mission"`) or the hourglass errand (`"hourglass"`). A real player in the party or alliance still wins (`realNear`). The trip is not dropped so the party can have the bot, and the bot does not leave the party. The party waits.

That is the smaller rule. Waiting until the party is idle in a city would hold every level-75 mission until the party happened to be standing in town. Leaving the party would break the camp party for the length of the trip. Both avoid the loop. Neither is needed once `travel()` has one owner.

`bots: <name> mission trip started (<reason>)` is printed when the trip is created. `<reason>` is `owns movement` for the bot who will walk the step (`bot_mission.cpp:4079`), `following` for a party member who is not the one talking (`bot_mission.cpp:3141`), and `rank` for a crystal trip (`bot_mission.cpp:3679`). `bots: <name> mission trip paused (<reason>)` is printed once per trip when the trip gives the zone back: `real player` (`bot_mission.cpp:3942`), `event area` (`bot_mission.cpp:3949`), or `party` (`bot_mission.cpp:3988`). `yieldLogged` (`bots.h:679`) stops the real-player line repeating every tick. MISSIONS off still drops the trip at the top of `onMission` and does not print either line.

## 1. Zone loop

Godfrey: Metalworks, Bastok Mines, Metalworks, then The Shrine of Ru'Avitau, then Aydeewa Subterrane. Fenuvi: Ru'Avitau, Aydeewa, then Windurst Woods, Port Windurst, Inner Horutoto Ruins. The city names are the nation route (`goTo` / `walkZoneIn`). Aydeewa Subterrane is the level 66-75 camp (`bot_camps_data.h:55`). Ru'Avitau is not a camp. It is an event area (`bot_mission.cpp:264`), so arriving there drops the trip (`bot_mission.cpp:3945-3950`).

MX already skipped the camp recruit and the head-out while the trip was set, and `follow` stood still for a Walk, Farm, or Bcnm trip. Two holes were left:

- `follow` still called `travel` for Follow act (`bot_ai.cpp:778` returns only when the act is not Follow; the cross-zone call is `bot_ai.cpp:812`). A member who is not the one talking is Follow. The next tick they can be the one talking again, so the same bot is zoned by the mission and then by follow, toward whoever the party or the key alliance is standing on. That leader is at the level-75 camp, or in Ru'Avitau with them.
- Once Ru'Avitau drops the trip, `missionHolds` is false. The camp recruit (`bot_ai.cpp:8231`) and the head-out return (`bot_ai.cpp:8311`, `bot_ai.cpp:8321`) can zone to Aydeewa. The mission starts again on the next check and zones through the nation cities. Five destinations in 30 seconds is the guard.

`travel` (`bot_ai.cpp:6394-6409`) is the remaining choke point. These callers are unchanged and all go through it, so a set trip refuses them:

- follow, `bot_ai.cpp:812`
- solo prey, `bot_ai.cpp:2192`, `bot_ai.cpp:2245`, `bot_ai.cpp:3909`, `bot_ai.cpp:3956`
- an activity spot, `bot_ai.cpp:3589`
- Dynamis markings, `bot_ai.cpp:5147` (still not a Dynamis zone; the entry zone)
- the camp gather, `bot_ai.cpp:8231`
- `returnUntil`, `bot_ai.cpp:8311` and `bot_ai.cpp:8321`
- the starter-zone login move, `bot_module.cpp:1071` (also skipped before the call)
- `balance`, `bot_module.cpp:2278` (also skipped before the call; key and JP bots were already excluded)

Shop, trade, and auction trips call `travel` from `think` as well. The same check covers them. Logout does not call `travel`. There is no rescue warp in this tree. A death still uses the homepoint packet.

The mission's own moves pass `"mission"` (`bot_mission.cpp:1090`, `bot_mission.cpp:2298`). The hourglass passes `"hourglass"` (`bot_hourglass.cpp:533`, `bot_hourglass.cpp:579`) so an errand that already left the party is not stuck behind a trip. A bazaar that deferred a move replays the same source (`bot_shop.cpp:2233`, `bot_ai.cpp:7296-7298`). The zone-loop count is only taken when a move is actually written, so a refused yank is not a hop.

With MISSIONS off the trip is cleared before any of this matters. `travel` sees no trip and moves as it did before.

## 2. Yamato pearl

`linkshell::AddOnlineMember` always returns false (`src/map/linkshell.cpp:467` in the server tree) after it has already put the character on the shell. `equipPearl` treated that false as failure and returned before `bindEquip` and `SaveCharEquip`. A pearl only showed as worn when `LoadEquip` reloaded a `char_equip` row from an earlier save. Seventeen JP bots had that row. One never did, so every later zone-in came back unworn, and the 30 second upkeep could not create the row.

That one miss is the full inventory, the zone, or the login, and all three hit the same function:

- A full bag makes `addLinkpearl` fail (`give` returns no slot). The pearl is never in the inventory, so there is nothing to equip.
- A zone change destroys the character. The new one wears whatever `char_equip` had. If the equip was never saved, they arrive bare. The old upkeep also ran during Disappear and then waited 30 seconds, so the tick they landed on was often skipped.
- The login tick can run the handout before `GetPlayerByID` sees the character. The script does nothing, and the throttle had already started.

`equipPearl` (`bot_linkshell.cpp:90-105`) now calls `AddOnlineMember` for the membership and then `bindEquip` and `SaveCharEquip` anyway. That is the same order the lua `addLinkpearl` equip path uses, which ignores the bool. The next zone-in loads the row.

Upkeep does not spend the 30 second gap while the character is zoning (`bot_linkshell.cpp:255`). The first tick back tries again and the save sticks. A key or JP pearl that is not in the bag gets one free inventory slot first (`ensureRoom`, `bot_linkshell.cpp:109`): one stack that is not equipment, a weapon, a linkshell, busy, or priced. Wanderers does not take that slot. If nothing can be dropped, the census says so.

The key census (`bot_module.cpp:893`) and the JP census (`bot_module.cpp:921`) each call `retryCohortPearl` (`bot_linkshell.cpp:345`) once, before the wearing count, for an online bot who is not wearing that shell. One line: `bots: <name> retries yamato pearl (wearing)`, or `still off`, `inventory full`, or `no shell`. The same words with `keystone`. A bot who is already wearing is not logged. Both censuses are inside the switch, so KEY_BOTS off and JP_BOTS off do not retry and do not log.

The equip save also applies to Wanderers, because it is the same `equipPearl`. A Wanderers pearl that was already in `char_equip` is unchanged. One that was sitting in the bag and never saved will now equip on the next upkeep. That is the handout the upkeep was already attempting.

## Not confirmed

This tree was not compiled, and the client was not launched. The server's `AddOnlineMember` was read, not run. A bag that is full of equipment only still cannot take a pearl. The census line then says `inventory full`.
