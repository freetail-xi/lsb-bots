# JOB_TR notes

Doors, lifts, boats, and airships for LandSandBoat bots. The server tree at `C:\Users\ryneb\src\freetail-server` was read only and was not changed. Nothing here compiles in this environment. The new calls were checked against the server headers (includes, const, types).

`bots.DOORS` defaults to false through `settingOr`. While it is off, `walkTo` is the path it was after Job PT: `moveToward`, or `guardWalk` when `PATH_GUARD` is on. No door packet is sent, and the new log does not print. `settings/bots.lua` was not edited.

`travel` (`bot_ai.cpp`) is still an instant zone change. It lands on the caller's point. A door, a lift, or a ship is only in the way when the bot is already in the zone and `walkTo` is covering the ground.

## Doors

### How a client opens one

The client sends `0x01A` `GP_CLI_COMMAND_ACTION` with `ActionID` `Talk` (`0x00`), `UniqueNo` the NPC id, and `ActIndex` the targid (`src/map/packets/c2s/0x01a_action.h`, processed in `0x01a_action.cpp`). Talk is refused while the character is dead, crafting, fishing, mounted, or in a costume. Otherwise, if the NPC is spawned, status normal, and within 6 yalms, the server calls `PAI->Trigger`.

`CAIContainer::Trigger` (`ai_container.cpp`) runs `luautils::OnTrigger`. The interaction lookup's default for `onTrigger` is `-1` (`scripts/globals/interaction/interaction_lookup.lua`: "Doors return -1 to open"). A return of `-1` is a door. `CTriggerState` (`ai/states/trigger_state.cpp`) then, if the animation is `CloseDoor`, sets `OpenDoor` and sets it back to `CloseDoor` 7 seconds after the state was entered. The animation values are `open_door` 8 and `close_door` 9 (`data/enums/animation.yaml`).

A script that calls `npc:openDoor()` does the same swing itself. The default duration is 7 seconds (`CLuaBaseEntity::openDoor` in `lua_base_entity.cpp`); a script can pass another. That path returns something other than `-1`, so `CTriggerState` does not also toggle the animation.

The first `Update` of the trigger state is the NPC's AI tick, which is the zone logic tick (`kLogicUpdateInterval`, 400 ms). The click and the visible open are not the same instant. The door stays open about 7 seconds from the click.

Navmesh door polygons are walkable the whole time. `DetourNavMesh` includes `SAMPLE_POLYFLAGS_DOOR` and excludes only disabled polygons (`navmesh/detour_navmesh.cpp`). Opening the animation does not change the mesh. A bot was never stopped by the door flag. What a player sees, when the mesh has a gap, is the bot sliding through a shut door. A doorway that was baked as a wall stays a wall after the animation opens. The click fixes the slide. It does not cut a hole in the mesh.

`CPathFind::path_` is private. There is no public list of waypoints. The part of the path the bot code can see is the bot's own position, which is on that path.

### Doors on the walks bots take today

Positions are from `kGuilds` (`bot_trade.cpp`), `kVendors` (`bot_shops_data.h`), `kCities` (`bot_auction.cpp`), and the Jeuno rows (`bot_shop.cpp`), against `data/zones/*/npcs.yaml`. "Crosses" below is a straight line between two destinations in the same zone that passes within 3 yalms of the door, and the door is more than 4 yalms from both ends, so it is not just the counter the bot is standing at. The real path follows the mesh and can bend. `travel` does not walk this line: it appears on the destination. The line is the same-zone errand, which is the walk `walkTo` actually does.

City doors in the starter nations are almost all unscripted. `OnTrigger` returns `-1`, and the 7 second swing is the whole behaviour. A few doors on these routes have a script and start an event.

Guilds. The anchor, then the door a same-zone walk actually meets:

| Guild | Zone | Door on the walk | Script |
| --- | --- | --- | --- |
| Clothcraft, Ponono | Windurst Woods | `Door:Weavers' Guild` (`_6p0`, and `_6p3` 5.2 yalms from the anchor) | none |
| Cooking, Piketo-Puketo | Windurst Waters | `Door:Culinarians' Guild` (`_6m0`, `_6m1` 5.5 yalms from the anchor) | none |
| Smithing, Ghemp | Metalworks | `Door:Blacksmiths' Guild` (`_6l1`, 16.8 yalms from the anchor) | none |
| Goldsmithing, Reinberta | Bastok Markets | `Door:Goldsmiths' Guild` (`_6j2`, 13.8 yalms from the anchor) | none |
| Bonecraft, Peshi Yohnts | Windurst Woods | `Door:Boneworkers' Guild` (`_6p1`, 9.3 yalms from the anchor) | none |
| Leathercraft, Faulpie | Southern San d'Oria | `Door:Tanners' Guild` (`_6e6`; `_6e7` is 12.5 yalms from the anchor) | none |
| Alchemy, Abd-al-Raziq | Bastok Mines | `Door:Alchemists' Guild` (`_6ia`) between the mines shops, not within 20 yalms of the anchor | none |
| Woodworking, Cheupirudaux | Northern San d'Oria | no door within 20 yalms of the anchor. A walk to Pirvidiauce crosses `Door:Blacksmiths' Guild` (`_6f4`) | none |
| Smithing, Mevreauche | Northern San d'Oria | the same guild's doors are 15 and 18 yalms away (`_6f4`, `_6f3`). No straight crossing in the sample | none |

Shops. Same-zone walks cross unscripted shop and guild doors in Southern and Northern San d'Oria, Bastok Mines, Bastok Markets, Metalworks, Windurst Waters, Windurst Woods, Windurst Walls, Port Windurst, Upper and Lower Jeuno, Selbina, Mhaura, Kazham, and Tavnazian Safehold (`Walnut Door` `_0q2`, 2.3 yalms from Komalata). Examples: `Door:Taumila's Sundries` (`_6eb`) in Southern San d'Oria, `Door:"Dragon's Claws"` (`_6j8`) and `Door:Trader's Home` (`_6j7`) in Bastok Markets, `Door:Ensasa's Catalysts` (`_6m7`) in Windurst Waters, `Door:"Durable Shields"` (`_6sa`) and `Door:Viette's Weapons` (`_6s7`) in Upper Jeuno, `Door:Weavers' Guild` (`_6w2`) in Selbina. Cabin doors on the ferry zones (`_641`/`_642`, `_651`/`_652`, and the pirate copies) sit 5 to 8 yalms from the shipboard guild vendors (Rajmonda, Chhaya, Lokhong). Those have no script.

Auction counters:

| Counter | Door a same-zone walk crosses |
| --- | --- |
| Bastok Markets | `Door:"Dragon's Claws"` (`_6j8`), `Door:Trader's Home` (`_6j7`) |
| Lower Jeuno | `Door:"Merry Minstrel"` (`_6t8`), and `Door:Aldo's Room` (`_6th`) on other shop walks in the zone |
| Windurst Woods | `Door:Chocobo Stables` (`_6p6`) between the counter and Quesse |
| Southern San d'Oria | none in the straight-line sample |

Jeuno bazaar rows:

| Row | Door |
| --- | --- |
| Lower Jeuno | `Door:"Merry Minstrel"` (`_6t8`) is 5.3 yalms from the first spot, and walks from the row cross it. Unscripted |
| Upper Jeuno | `Door:"Durable Shields"` (`_6sa`), `Door:Viette's Weapons` (`_6s7`), `Door:M & P's Market` (`_6s3`), `Door:House` (`_6s2`, `_6s4`). Unscripted. `Door:"Marble Bridge"` (`_6s1`) is also on those walks and is scripted |
| Port Jeuno | the row itself is not within 8 yalms of a door. A walk from Challoux to Gekko crosses `Door:Jeuno Duty-Free` (`_6uh`), unscripted |

Scripted doors a straight walk can meet. These are not clicked. The click starts an event, and the next think finishes events the bot did not open on purpose (`think` calls `finishEvent`). Finishing one of these is the part that takes gil:

| Door | Where | What the script does |
| --- | --- | --- |
| `Door:"Marble Bridge"` (`_6s1`) | Upper Jeuno, on bazaar walks | `startEvent` on a welcome schedule (`npcs/_6s1.lua`) |
| `'Gate: The Pit'` (`_1e9`) | Aht Urhgan Whitegate, between Bajahb and the other Whitegate shops | event |
| `Door:Departures Exit` (`_6k8`) | Port Bastok, between Denvihr and the docks | airship pass and 200 gil |
| `Door:Departures Exit` (`_6g9`) | Port San d'Oria, 6.5 yalms from Albinie | airship pass and 200 gil |
| `Door:Departures Exit` (`_6u4`, `_6u8`, `_6ua`, `_6ue`) | Port Jeuno airship terrace | the same, one door per ship. Not on the bazaar row's straight line. A curved path can still come within 3 |

### What was built

Only the unscripted case, and only on a guild, shop, bazaar, or auction `walkTo`. Those four call sites pass the bot and the packet system. Every other `walkTo` (prey, citizen, fishing, camp, a song) leaves the new arguments null, so a door beside that walk is not clicked.

`holdDoor` (`bot_ai.cpp`) runs at the start of `walkTo` and returns immediately when `DOORS` is off. When it is on, a door is clicked only if all of these hold:

- Look size `MODEL_DOOR`, `door_id` set, animation `CloseDoor`, status normal, spawned, not content-disabled.
- Not `GetUntargetable()` and not `alwaysRelevant()`. Metalworks elevator doors are both. Their entity flags are 6147, which includes the untargetable bit. House and guild doors are 4099 and are targetable. The elevator handler also marks its doors always relevant.
- No `onTrigger` in `./scripts/zones/<zone>/npcs/<script>.lua`, looked up with `luautils::getCachedFileFunction` on the same path `OnTrigger` uses. A valid function means the click can start an event. The door is left shut and the bot walks the way it did before.
- Within 3 yalms in 3D, which is inside the server's 6 yalm talk range, and still ahead of the bot toward the goal (the flat dot product is positive). A door the bot has already passed is not clicked.
- At most one click per bot per 5 seconds (`throttle`, key `0xD1000`).

The packet is the same `Talk` `sendAction` already uses for a battlefield entrance. The log, once, is `bots: <name> opens <door> in <zone>`. The door name is the display name (`packetName`), or the script name when the yaml has none. The zone name goes through `prettyName`.

The bot then stands. The next ticks look the door up by targid. When the animation is `OpenDoor`, the walk continues, with most of the 7 seconds still left. If the door never opens, the stand lasts 2 seconds and the walk continues anyway, so a door that is a wall in the mesh does not pin the bot. `PATH_GUARD`'s stuck window treats a gap of more than 2 seconds as a pause, not as being stuck.

## Lifts

The server's elevators are `ElevatorHandler` (`src/map/transports/elevator_handler.cpp`, `elevator.cpp`). A platform names a lower door and an upper door. A timed lift (`xi::Elevator::TimedAutomatic`) runs itself off the Vana'diel clock. A lever lift waits to be pulled. While the platform is at a floor, that floor's door is `OpenDoor` and the other is `CloseDoor`. The doors shut when the leg ends, the platform plays `ElevatorUp` or `ElevatorDown` for `travel` seconds, and the arrival door opens. The handler ticks every 400 ms with the ships (`kTransportTickInterval`).

The yaml lists platforms only in Pso'Xja, Palborough Mines, Fort Ghelsba, Davoi, and Metalworks. Port Jeuno has no elevator NPC, and neither does Bastok Mines. Whatever retail uses between the Port Jeuno terrace and the docks, or inside Bastok Mines, is not an elevator entity in this data. Port Jeuno's zone lines leave the zone or nudge a few yalms (`zmrs`). They are not a lift.

Metalworks has two timed platforms, both `travel` 8 seconds and `period` 18250 ms, so a leg is about 18 seconds and the cab is moving for 8 of them. Door delay is unset, so the door shuts as the cab leaves. The doors are `_6ls`/`_6lu` and `_6lt`/`_6lv`, around `(-53, -12)` and `(-59, 0)`. Ghemp, the smithing anchor, is `(-112.9, 2.0, 27.8)`, on the guild floor, not in the shaft. `travel` lands on that floor. A same-zone walk that happens to pass the shaft must not click those doors: the click would fight the schedule, and the doors are untargetable, so the new code skips them.

A bot cannot ride a platform by walking onto it unless the mesh already connects the floors. The animation does not move the navmesh. Standing on the platform is not something `walkTo` knows how to do, and the cab's position is driven by the client from a timestamp (`TransportTimestamp`), not by a path.

## Boats and airships

`transport` in each `zone.yaml` is the schedule. `ShipHandler` builds one `Ship` per run (`src/map/transports/ship_handler.cpp`, `ship.cpp`). Phases run back to back for `every` seconds: arriving, docked, closing, departing. On `docked` the boarding door swings open. On `closing` it shuts (a few seconds, so the door is closed before the ship moves). On `departing`, `CZoneEntities::TransportDepart` collects every character inside the run's boundary and calls `OnTransportEvent`.

The boundary is a cuboid registered in the zone script. The event is a cutscene, not a walk.

Port Jeuno airships (`data/zones/port_jeuno/zone.yaml`), each `every` 864 seconds (14.4 minutes). Docked is 118 to 152 seconds depending on the ship. The door is shut for the closing phase (2 or 3 seconds) and the door animation is forced shut on departure.

| Run | Door | Boundary | Key item |
| --- | --- | --- | --- |
| Jeuno–Kazham | `_6uv` | 477 | `AIRSHIP_PASS_FOR_KAZHAM` |
| Jeuno–San d'Oria | `_6us` | 474 | `AIRSHIP_PASS` |
| Jeuno–Windurst | `_6uu` | 476 | `AIRSHIP_PASS` |
| Jeuno–Bastok | `_6ut` | 475 | `AIRSHIP_PASS` |

`Port_Jeuno/Zone.lua` `onTransportEvent` starts a hidden boarding event when the key item is held, and an "ashore" event when it is not. The departure doors in the table above (`_6u4` and the others) are a second check: the script starts an event and `onEventFinish` takes 200 gil if the player is standing in the doorway. Without the pass, or with less than 200 gil, it starts the refusal event instead.

Selbina–Mhaura (`data/zones/selbina/zone.yaml`) is `every` 1152 seconds (19.2 minutes), docked 192 seconds, door `_6ww`, boundary 485. The key item is `FERRY_TICKET`. With it, `Selbina/Zone.lua` starts event 200 and the finish zones onto `Ship_bound_for_Mhaura` (or the pirate ship, 10 percent, chosen on the game hour). Without it, event 204, and the player stays in town. The ship zone's `onTransportEvent` is event 512, and the finish zones to the other port. Mhaura, the three nation ports, Kazham, and the other ferries follow the same shape: a boundary, a ticket or pass, a cutscene, a ship zone, a second cutscene.

A bot could ride one the way a player does only by standing in the boundary during the docked window, holding the key item, and getting through both events. `think` already finishes an event it did not open for a gather or a battlefield, so a transport cutscene would be finished on the next tick. That finish is exactly where the airship door takes 200 gil, and where a missing ticket leaves the bot in town after a refusal. The wait is the rest of the cycle: up to 1152 seconds for a ferry dock, up to 864 for an airship, and then the voyage itself (the ferry is at sea for most of its 1152 seconds; an airship is away for most of its 864). That is a long time for one bot to be unavailable, on top of the gil and the key item. `travel` already crosses the zone.

## Recommendation

Doors on the four errands: use them like a player, for an unscripted closed door only. That is what `DOORS` does. A player watching a bot walk into the weavers' guild sees the door open and the bot go through, instead of the bot sliding through the wood. The risk that was refused is the scripted door: Marble Bridge, the Pit, and the airship departure exits. Those stay shut. A door the mesh baked as a wall still stops the path; the bot waits at most 2 seconds and then takes the old walk, and `PATH_GUARD` still gives up if the walk is actually stuck.

Lifts: keep `travel`. The only lift on a zone these errands use is the Metalworks pair, and the smithing stand is not on it. Port Jeuno and Bastok Mines do not have an elevator NPC here. Boarding a cab would mean standing on a moving platform the mesh does not follow, and clicking its door fights the clock.

Boats and airships: keep `travel`. Riding one costs a ticket, sometimes 200 gil, two cutscenes, and up to one full schedule plus the voyage (about 14 minutes for an airship, about 19 for the Selbina ferry) during which that bot does nothing else. A missed pass strands the click in a refusal event. Players already see bots appear at the destination. That is the right trade.

## Changes

`settings/bots.lua` was not edited. A missing key reads as false via `settingOr`.

`settings/bots.lua.example:113`

```lua
DOORS                = false, -- A guild, shop, bazaar, or auction walk clicks a closed door it comes within 3 yalms of
```

`bots.h:453` `doorWait`, `doorWaitTarg`, `doorWaitFrom` on `Bot`. They stay zero while the flag is off, and nothing reads them then.

`bots.h:592` `walkTo` takes an optional `Bot*` and `PacketSystem*`. The defaults are null. Callers that do not pass them are unchanged.

`bot_ai.cpp:28` includes `map/packets/entity_update.h` for `MODEL_DOOR`. `bot_ai.cpp:41` includes `data/enums/animation.h`.

`bot_ai.cpp:4537` the comment and `holdDoor`. `bot_ai.cpp:4634` `walkTo` calls it before `pathGuard` / `moveToward`, and returns while the bot is standing at a door it just clicked.

The four walks that pass the bot through:

| Walk | Call |
| --- | --- |
| Guild | `bot_trade.cpp:2421` |
| Shop | `bot_shop.cpp:907` |
| Bazaar | `bot_shop.cpp:1964` |
| Auction | `bot_auction.cpp:1411` |

## Test plan for M1RV

`DOORS` stays false in `settings/bots.lua` unless the test turns it on. This tree does not write that file. `PATH_GUARD` can be either value. The door stand is independent of it.

1. Flag off. A bot walking to a guild, a shop, the auction counter, or a Jeuno row takes the same path as before. No `bots: <name> opens` line. A shut guild door stays shut while the bot walks through the gap.
2. Flag on. In Windurst Woods, send a bot who is already in the zone from Meriri (or anywhere outside) to Ponono. The walk meets `Door:Weavers' Guild`. One line, `bots: <name> opens Door:Weavers' Guild in Windurst Woods`. The door animation opens, the bot stands for under a second, then walks through. The door shuts again after about 7 seconds. The same for the cooking guild door in Windurst Waters and the goldsmiths' door in Bastok Markets.
3. Two shut unscripted doors within one walk, the second reached inside 5 seconds of the click. Only one `opens` line. The second door stays shut and the bot does not stand at it.
4. Upper Jeuno, a walk that passes `Door:"Marble Bridge"`. No `opens` line, no cutscene, no gil change. Port Bastok, a walk that passes `Door:Departures Exit`. Same: no event, no 200 gil taken. The bot keeps walking.
5. Metalworks, a walk that passes the elevator doors (`_6ls`, `_6lu`, `_6lt`, `_6lv`). No click. The cab still runs on its own clock, one door open at the floor it is at, the other shut.
6. Flag on, a prey walk, a citizen walk, and a fishing walk that pass a shut guild door. No `opens` line. Those calls leave the route pointer null, so no door is considered.
7. A door that stays `CloseDoor` after the click (or a bot pushed off it). The bot stands at most about 2 seconds, then walks. It does not stay there until `PATH_GUARD` gives up. With `PATH_GUARD` on, that stand does not by itself print `stuck going to`.
8. Flag off again. Same as step 1.
