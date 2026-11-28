# JOB_SA4 notes

Quiet zones (scaling stage A4). `QUIET_ZONES` defaults to false (`bots.h` lines 66–70, `settings/bots.lua.example` lines 50–55). `settings/bots.lua` was not edited, so a tree that does not set the key stays off: `settingOr` returns false when the key is missing. Nothing was committed. The game was not launched. The server tree was not edited.

The cut is in the bot module. `CZoneEntities::ZoneServer` is its own 400 ms job and is not inside the module tick, and `OnZoneTick` runs only after the character updates (`server-grokbuild/src/map/zone_entities.cpp` line 2260). Skipping that loop would skip combat, regen, and AI (`charTick`, lines 1928–1959). The module cannot stop the loop. It stops the bot-to-bot copies.

## Where the cost is

A character update is built in `CCharEntity::PostTick` when `updatemask` is set, at most every 250 ms, and handed to `UpdateEntityPacket` (`server-grokbuild/src/map/entities/char_entity.cpp` lines 1224–1232). Bots set that mask when they move (`bot_move.cpp` line 357, `bot_ai.cpp` line 8407) and the server sets it again for HP, status, and combat.

`UpdateEntityPacket` (`zone_entities.cpp` lines 1467–1524) walks the nearby characters on the spatial grid and, when `hasEntitySpawned` is true, builds or refreshes a `0x0D` / `0x0E` on that character's packet list (`char_entity.cpp` lines 423–458). That path does not go through `pushPacket`, so `OnPushPacket` never sees it and cannot refuse it. `hasEntitySpawned` for a PC is `SpawnPCList` (`charutils.cpp` lines 7498–7517).

`PushPacket` for `CHAR_INRANGE` walks every character in the zone, then copies (`zone_entities.cpp` lines 1526–1648). `0x00E` and `0x028` are copied only when the recipient's spawn list contains the entity (lines 1576–1640). Chat, emotes, and battle messages are not those two types, so they are copied to anyone in range.

Spawn lists are filled at insert. `TryAddToNearbySpawnLists` adds a new PC to every nearby character and queues an `ENTITY_SPAWN` (`zone_entities.cpp` lines 189–204). Bots never send `0x015`, and `0x015` is what sets `requestedInfoSync` and runs `SpawnPCs` (`packets/c2s/0x015_pos.cpp` lines 101–106, `zone_entities.cpp` lines 2246–2249). A bot's `SpawnPCList` is therefore not capped at 32 (`zone_entities.cpp` lines 80–86). Everyone within 50 yalms at login stays on it. A city of a few hundred bots is one update per pair whenever a mask is set.

`think` already pops the whole list and keeps only chat, an emote, a party request, and a call for help (`bot_ai.cpp` lines 10939–11076). `clearPacketList` (`char_entity.cpp` lines 383–396) would drop those and also wipe `SpawnMOBList`, which aggro and a player's mob AoE both read (`zone_entities.cpp` `tapMobAggro` line 872, `targetfind.cpp` lines 289–301). It is not used.

## The cut

With the switch on, a bot whose zone is not in `occupiedZones` (`bot_world.cpp` lines 872–893; a Mog House counts) is quiet. The check is once per tick (`bot_module.cpp` lines 1354–1370).

1. `think` pops the list and keeps chat (`0x017`), an emote (`0x05A`), a party request (`0x11D`), and a call for help (`0x029`) (`bot_ai.cpp` lines 10939–11076). `quietDrain` (`bot_module.cpp` lines 788–816) does that same pop only when this tick does not call `think`: leaving (line 1438), a queued logout (lines 1447 and 1471), a pending zone-in (line 1466), or a session that ends this tick (line 1494). `drainIfQuiet` is lines 1415–1426. Running the drain before `think` popped those four and pushed them again. `popPacket` clears the entity-update map and a pending `0x5B` (`char_entity.cpp` lines 461–477).
2. After settle, chat, and any zone-in this tick, `quietRelease` (`bot_module.cpp` lines 826–842, called at 1733) clears that bot's `SpawnPCList` and clears only the `UPDATE_POS` bit. `UPDATE_HP` stays. `CCharEntity::PostTick` pushes `GP_SERV_COMMAND_GROUP_ATTR` to the alliance when that bit is set (`char_entity.cpp` lines 1240–1247), which is how a real player in another zone on this map gets the bot's HP, MP, and TP. No despawn packet is sent. `SpawnMOBList` is left alone.

`UpdateEntityPacket` then finds no bot recipient who has the sender spawned. A movement-only mask set during `think` is already zero before the next zone tick. A zone tick can still set a mask of its own (regen, combat) and still call `UpdateEntityPacket`. An HP or status mask set during the bot tick is not wiped, so that call can run for it too. The spatial query runs. The char-update packet is not built for the other bots.

`PushPacket` still walks the zone. `0x028` is not copied onto a bot with an empty PC list. Chat, emotes, and battle messages are still copied, and `think` still reads them.

A party invite does not depend on the queued packet. The server writes `InvitePending` and then pushes `0x0DC` (`packets/c2s/0x06e_group_solicit_req.cpp` lines 129–133). `think` accepts from `InvitePending` (`bot_ai.cpp` line 11668). A `/prcmd` join is the `0x11D` that is kept. Call for help is battle message 19 (`bot_ai.cpp` line 11073). A trade is `TradePending` on the character; `declineTrade` does not read the packet.

With the switch off, `forQuietBots` returns before `quietRelease` (`bot_module.cpp` lines 1357–1359) and `drainIfQuiet` returns before `quietDrain` (lines 1417–1419). `think` is unchanged. The minute line is not printed. Lists and masks stay as they are only if the switch has not been on in this process. Turning it on clears each quiet bot's `SpawnPCList`. Bots never send `0x015`, and `0x015` is what runs `SpawnPCs`. Turning the switch off does not refill those lists. `TryAddToNearbySpawnLists` adds only a character who zones in. Bot-to-bot `0x0D` and `0x028` stay off until a restart, or until each bot zones.

## A player walking in

The arriving character's view is not built from the bots' spawn lists or from the updates that were skipped.

`TryAddToNearbySpawnLists` only adds the new character onto people already there. The player's own list is filled by their client `0x015`: `SpawnMOBs` / NPCs / pets / trusts immediately, then `requestedInfoSync`, then `SpawnPCs` on the zone tick (`0x015_pos.cpp` lines 101–106, `zone_entities.cpp` lines 1215–1276). `SpawnPCs` scores PCs from the spatial grid and sends `ENTITY_SPAWN` with `UPDATE_ALL_CHAR` (`0x1F`, `base_entity.h` line 69). That packet is filled from the live character: position (`char_update.cpp` lines 259–262), HP (line 285), animation (`server_status`, line 286), equipment and model (lines 386–398), and name (lines 421–423). It does not read `updatemask` or anyone's queued packets.

While the player remains, the zone is in `occupiedZones` and the cut stops, so later movement is broadcast again. The player's `SpawnPCList` is what `hasEntitySpawned` checks for those broadcasts. Bot lists that were cleared stay empty of the bots already standing there. A later zone-in runs `TryAdd` and adds only the character who arrived. That does not remove the player’s list, and it does not put the other bots back on each other.

What to watch, with `QUIET_ZONES` true and `ACTIVE_EVERYWHERE` off:

- Zone in to a camp that already has bots and no other real player. The bots within 45 yalms show, up to 32, with the position, equipment, animation, and name they have now. Standing still for a few seconds does not make them pop in late: the spawn packet is the full character, not a follow-up update.
- Walk into range of a bot who was outside 45 yalms. The next `0x015` sync adds them the same way.
- A bot who then moves, changes gear, or swings is still updated, because the zone is no longer quiet.
- Say something, invite one, and pull a mob that calls for help. The bot still answers. Those three do not use `SpawnPCList`.

`m_isGMHidden` would have skipped `UpdateEntityPacket` entirely, and it would also have made `SpawnPCs` and `0x016` skip the bot, and it would have set the invisible and silenced flags on the spawn packet. That was not used.

## The minute line

Once a minute, next to the existing `bots: tick` line, only while the switch is on (`bot_module.cpp` lines 1144–1147):

`bots: quiet zones: <n> zones, <m> spawn entries dropped`

`n` is the distinct zones the cut ran in during that minute. `m` is `SpawnPCList` entries cleared when the list was not already empty (`bot_module.cpp` lines 832–835). That is the list login filled, or a list a later zone-in filled again. A clear of an empty list adds nothing. Packets `think` would have dropped are not in `m`. The per-tick fan-out is not built, so it is not in `m` either.

The first minute in a crowded camp is the large one: login already put every nearby bot on the list, and that list is dropped. After that, `m` falls until the next zone-in. `n` staying above 0 is the sign the cut is still on. Zone time is not in this line. `ZoneServer` is outside the module timer. The A4 measure is that zone's time (Tracy `CZoneEntities::ZoneServer` / `UpdateEntityPacket`) with the switch on and off, at about 580 bots in one camp and `ACTIVE_EVERYWHERE` off. The module `bots: tick` line can stay where it is; this cost was never inside it.

## Risks

- `PushPacket` still walks every character in the zone. The copies of `0x028` stop. Chat, emotes, and battle messages are still copied, on purpose.
- A zone tick that sets `updatemask` after the bot tick still calls `UpdateEntityPacket`. The query remains. The packet for the other bots does not. An HP or status bit left set by the bot tick does the same: the query runs, the other bots are not copied, and the alliance group update still goes out.
- `UpdateEntityPacket`'s non-grid path still builds a packet for every character in the zone when the type is `ENTITY_SPAWN` or `ENTITY_DESPAWN`, when `alwaysInclude` is set, or when the spatial grid is empty (`zone_entities.cpp` lines 1512–1523). That path does not look at spawn lists. A wave of logins into a bot-only city still does that N-squared build. `think` drops the copies. `quietDrain` drops them when `think` does not run. The build is the part the cut does not remove.
- `0x00E` mob updates are still built for `SpawnMOBList`, then dropped from the bot's queue. Aggro is unchanged.
- After a player arrives, or after `QUIET_ZONES` is turned off, bot-to-bot visual packets stay off until each bot zones, or the process restarts. The player’s own spawn list is the one their client uses. `TryAdd` on the next zone-in adds only that character.
- A player who zones in during the gap after a quiet release and before the next bot tick gets the spawn packet immediately. The following movement broadcast waits until that next bot tick sees the zone as occupied and stops clearing the position bit. One tick.
- An instance zone is occupied if any instance of that zone id has a real player. That is the same `occupiedZones` the idle check uses. An empty instance of a busy zone is not quiet.
- The four kept packets are put back through `pushPacket` only for a bot whose `think` did not run. They are not `ITEM_MAX`, so the wardrobe hook does not write SQL. A packet capture of that bot logs those four again on the drain. A bot that does think is not drained, so those four are logged once.

## Review fixes

- `bot_module.cpp:837` important: fixed. `quietRelease` clears only `UPDATE_POS`. The empty `SpawnPCList` still stops the bot-to-bot fan-out, and `UPDATE_HP` still reaches `PostTick`'s alliance `GP_SERV_COMMAND_GROUP_ATTR` push.
- `bot_module.cpp:1412` nit: fixed. `quietDrain` runs only for a quiet bot whose `think` is skipped this tick (leaving, queued logout, a session ending this tick, or a pending zone-in). A bot that thinks already pops the list.
- `bot_module.cpp:834` nit: fixed. The minute line counts `SpawnPCList` entries on a clear where the list was not empty, and reports them as spawn entries dropped. Drained packets are not counted.
- `bot_module.cpp:836` nit: fixed. The settings comment and these notes say a restart or each bot zoning again is required before bot-to-bot updates return, after the switch has been on.
- `bot_module.cpp:1713` nit: fixed. The risks note that `UpdateEntityPacket`'s non-grid path still builds one packet per character for spawn, despawn, `alwaysInclude`, or an empty spatial grid.
