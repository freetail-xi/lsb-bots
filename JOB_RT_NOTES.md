# Job RT notes

`MOVE_SHIPS` defaults to false (`settings/bots.lua.example:243`, `bots.h:781-787`). It does nothing unless `MOVE_MISSIONS` is also on. `FRESH_START` forces it on (`settings/bots.lua.example:26`, `bots.h:787`). With the switch off the search never adds a ferry, an airship, or a dungeon exit (`bot_route.cpp:769`), and a missing line still logs `no zone line`. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

The edges are a static table (`bot_route.cpp:1864`, `:1889`), read when a plan expands a zone. A dock wait compares the transport clock (`bot_route.cpp:1968-1991`) inside the hop (`bot_route.cpp:3438`). It is not a search. The stock zone script buys the ticket, boards, and `setPos`s. This code sends the event option the script already reads (`bot_route.cpp:3747`, `bot_ai.cpp:10995`). No key item is granted. The 500,000 gil Airship Pass is not bought.

A ship or an exit stays on the same search layer, so the walk continues after it (`bot_route.cpp:2031`). A ride whose walk, wait, and voyage already pass `MOVE_HOP_MINUTES` (default 30) is not added (`bot_route.cpp:2112`). A route that used a ship or an exit and still ends over the cap instant-hops as `hop cap` (`bot_route.cpp:733`, `:3904-3910`, `:3878-3888`). A line-only route over the cap still fails the errand.

## What the soak was missing

The zone graph is the directed `zonelines` in each `zone.yaml`. These five pairs never had an outbound line to the continent:

| Pair | Why there is no zone line |
| --- | --- |
| Yuhtunga Jungle -> Lower Jeuno | Yuhtunga lines to Kazham, Sea Serpent Grotto, Yhoator, and Ifrit's Cauldron (`data/zones/yuhtunga_jungle/zone.yaml:15`). Kazham lines only back to Yuhtunga (`data/zones/kazham/zone.yaml:15`). Elshimo meets the continent on the Kazham–Jeuno airship. |
| Upper Delkfutt's Tower -> Lower Jeuno | Every line stays in Upper Delkfutt (`data/zones/upper_delkfutts_tower/zone.yaml:13-31`). The way out is the Cermet Door. |
| Spire of Vahzl -> Lower Jeuno | The only line is to Promyvion-Vahzl (`data/zones/spire_of_vahzl/zone.yaml:12`), and that zone lines back. The way out is the aureole. |
| Spire of Dem -> Lower Jeuno | The only line is to Promyvion-Dem (`data/zones/spire_of_dem/zone.yaml:12`). The way out is the aureole. |
| Windurst Walls -> Norg | Windurst Walls lines to Windurst Waters, Windurst Woods, and Toraimarai Canal (`data/zones/windurst_walls/zone.yaml:15-33`). Those reach Port Jeuno on foot. Norg lines only to Sea Serpent Grotto (`data/zones/norg/zone.yaml:15`). No ship from the continent docks at Norg. |

## Yuhtunga Jungle -> Lower Jeuno

Cause: Elshimo has no zone line to Quon or Mindartia. The player bridge is the Kazham airship, and it asks for `AIRSHIP_PASS_FOR_KAZHAM` (`scripts/zones/Kazham/Zone.lua:35-41`, `scripts/zones/Port_Jeuno/Zone.lua:12`).

Fix: with that pass already on the character, the edge is Kazham to Port Jeuno (`bot_route.cpp:1884`). Yuhtunga already has a line to Kazham, and Port Jeuno already has lines to Lower Jeuno. Without the pass the edge is not offered (`bot_route.cpp:1937-1938`). The instant hop then logs `needs kazham airship pass` (`bot_route.cpp:2999-3006`). With the pass, a departure that does not fit the hop cap logs `ship wait` (`:3008`). A route that boards and then runs past the cap logs `hop cap`.

Log lines, once each: `bots: <name> walks to the kazham airship toward Port Jeuno` (`bot_route.cpp:3620`), `bots: <name> waits for the kazham airship toward Port Jeuno` (`:3644`), `bots: <name> boards the kazham airship toward Port Jeuno` (`:3543`). The gap line is `bots: walk data gap Yuhtunga Jungle -> Lower Jeuno (needs kazham airship pass)` (`:2878`).

Test alone: `MOVE_MISSIONS` and `MOVE_SHIPS` on. One bot in Yuhtunga Jungle whose trip goal is Lower Jeuno. Without the Kazham pass, the gap line above is the pass, then the usual instant hop. With the pass, and the next Kazham departure inside the 30 minute cap, the three airship lines are the pass. The pass is the quest key item. Do not buy it.

## Upper Delkfutt's Tower -> Lower Jeuno

Cause: no line leaves the tower.

Fix: door `_4e1` at (320, 13.511, 20), event 2, option 1, lands in Lower Delkfutt (`scripts/zones/Upper_Delkfutts_Tower/npcs/_4e1.lua:9-15`, `data/zones/upper_delkfutts_tower/npcs.yaml:341-343`). The row is `bot_route.cpp:1890`. Lower Delkfutt already lines to Qufim, and Qufim to Port Jeuno. No key item.

The same table adds the Middle Delkfutt porter, which also has no outbound line. Standing in cuboid 1 starts event 0; option 1 lands in Lower Delkfutt (`scripts/zones/Middle_Delkfutts_Tower/Zone.lua:8`, `:47-62`, `bot_route.cpp:1891`). Spire of Holla and Spire of Mea use the same aureole pattern (`bot_route.cpp:1893-1894`).

Log line: `bots: <name> walks to the delkfutt door toward Lower Delkfutt's Tower` (`bot_route.cpp:3476`). A missing or content-disabled door is remembered for that trip (`bot_route.cpp:3430`) and the pair falls through to `no zone line`.

Test alone: `MOVE_MISSIONS` and `MOVE_SHIPS` on. One bot in Upper Delkfutt's Tower whose trip goal is Lower Jeuno, not already on the door. The walk line is the pass. The bot then uses the existing zone lines. Option 0 would leave them in the tower; the event hook sends option 1 (`bot_ai.cpp:10995`, `bot_route.cpp:3761-3768`).

## Spire of Vahzl -> Lower Jeuno

Cause: the spire and Promyvion-Vahzl only line to each other.

Fix: Radiant Aureole, event 15, option 1, to Pso'Xja (`scripts/zones/Spire_of_Vahzl/npcs/Radiant_Aureole.lua:8-14`, `bot_route.cpp:1895`). Pso'Xja is on the main zone graph, so the rest of the trip is zone lines to Lower Jeuno. The aureole is CoP content (`data/zones/spire_of_vahzl/npcs.yaml:231`). If that NPC is content-disabled, the exit is skipped and the pair logs `no zone line`.

Log line: `bots: <name> walks to the spire exit toward Pso'Xja` (`bot_route.cpp:3476`).

Test alone: `MOVE_MISSIONS` and `MOVE_SHIPS` on, CoP content enabled. One bot in Spire of Vahzl whose trip goal is Lower Jeuno. The walk line is the pass.

## Spire of Dem -> Lower Jeuno

Cause: the spire and Promyvion-Dem only line to each other.

Fix: Radiant Aureole, event 14, option 1, to Konschtat Highlands (`scripts/zones/Spire_of_Dem/npcs/Radiant_Aureole.lua:9-15`, `bot_route.cpp:1892`). Konschtat is on the main zone graph. If the walk from Konschtat to the goal is over the hop cap, the instant hop logs `hop cap` instead of failing the errand.

Log line: `bots: <name> walks to the spire exit toward Konschtat Highlands` (`bot_route.cpp:3476`).

Test alone: `MOVE_MISSIONS` and `MOVE_SHIPS` on, CoP content enabled. One bot in Spire of Dem whose trip goal is Lower Jeuno. The walk line is the pass.

## Windurst Walls -> Norg

Cause: Windurst can walk to Port Jeuno. Norg cannot be reached from there by a zone line or by any ship that docks on the continent. The player route is the walk to Port Jeuno, the Kazham airship, then Kazham to Yuhtunga to Sea Serpent Grotto to Norg (`data/zones/sea_serpent_grotto/zone.yaml:13-19`). The pirate ships still arrive at Selbina or Mhaura. The RoV NPCs that `setPos` to Norg are not used.

Fix: the Kazham airship edge (`bot_route.cpp:1885`), only when the bot already holds `AIRSHIP_PASS_FOR_KAZHAM`. The ordinary `AIRSHIP_PASS` is a shortcut from Port Windurst to Jeuno. Without it the bot walks; that land route already exists. Without the Kazham pass the instant hop logs `needs kazham airship pass`. The continent walk plus the flight often does not fit 30 minutes, and that attempt logs `ship wait` or `hop cap`.

Log lines are the Kazham airship lines above, or `bots: walk data gap Windurst Walls -> Norg (needs kazham airship pass)`.

Test alone: `MOVE_MISSIONS` and `MOVE_SHIPS` on. One bot in Windurst Walls whose trip goal is Norg, without the Kazham pass. The gap line is the pass. With the pass, either the airship lines or `ship wait` / `hop cap` is the pass. A `no zone line` line for this pair means the switch was off.

## Ferries and what is still a hop

The ferry rows follow each dock's transport block: buy the ticket, stand outside a shared berth until that ship's docked window, walk in, and let `TransportDepart` start the boarding event.

- Selbina–Mhaura, both ways (`bot_route.cpp:1866-1867`). Lucia sells only from outside the dock line and grants the ticket only once the finish is inside it (`scripts/zones/Selbina/npcs/Lucia.lua:11-23`). The hook walks onto the dock while that event is open, then sends the option (`routeRideHold`). The ticket costs 100 gil. Mhaura's two boats share boundary 493; the bot waits at Felisa until this boat's window (`bot_route.cpp:3608`), because the finish sends hour % 8 == 0 to Selbina and hour % 8 == 4 to Al Zahbi (`scripts/zones/Mhaura/Zone.lua:109-124`).
- Mhaura to Whitegate needs a boarding permit and a ferry ticket (`bot_route.cpp:1869-1871`, `scripts/zones/Mhaura/Zone.lua:72-87`). Whitegate to Mhaura needs the ferry ticket only; that zone does not check the permit. Without the permit the Mhaura departure logs `needs boarding permit` (`bot_route.cpp:3010-3014`). Without 100 gil and without a ticket it logs `needs ferry ticket`.
- Whitegate–Nashmau uses the silver sea ticket (`bot_route.cpp:1873-1875`).

A ticket the bot already holds is not bought again. The script deletes the gil.

Still an instant hop, and not a new edge:

- The Bibiki Bay manaclipper. Both piers are trigger areas inside Bibiki Bay. The ride never changes zone.
- The Carpenter's Landing barge. Its cycle is 3456 seconds, which is already over the hop cap, and it does not bridge the five pairs above.
- Adoulin, Tavnazia, the sky and sea zones, and the [S] zones. A [S] zone whose goal is in the present still uses the existing `past zone` fallback.

## How the switch stays off

`moveShipsOn` is false when `MOVE_SHIPS` is false and `FRESH_START` is false (`bots.h:781-787`). The search then has no ride or exit edges. `giveUp` leaves the reason as `no zone line` (`bot_route.cpp:3030`). `routeRideOption` returns nothing when the switch is off, and also when the current hop is not a ride or an exit, so `bot_ai.cpp` still ends the event with option 0. A job trip's own ToAU ferry (`bot_mission.cpp:5526`) is unchanged.

## Review fixes

- Hop cap with a ship or exit (`bot_route.cpp` resume, important): fixed. `resume` copies `serviceOver` onto the walk before it resets the search, and the over-cap check reads that flag. A chain that used a ship or an exit and still ends over the cap instant-hops as `hop cap`.
- Ferry wait priced from now (`bot_route.cpp` untilDepart, important): fixed. The wait is the seconds until departure measured from now plus the walk already planned to the dock.
- Selbina ticket teleport (`bot_route.cpp` routeRideOption, important): fixed. Lucia's event stays open while `moveToward` walks across the dock line. The option is sent once `z` is inside it. The position write is gone.
- Service stall (`bot_route.cpp` runService, important): fixed. `progressStalled` runs on the walks to a seller, a dock, or an exit. A ticket talk, an exit talk, or the porter stand that never opens is dropped after two `kTouchWait` cycles, and the search tries another route. A dock clock still waits for the ship.
- Ride with no path (`bot_route.cpp` runService, important): fixed. A ferry or airship with no seller or no path is remembered on `rideMiss`, the plan is dropped, and the search runs again without that ride. The instant hop waits until nothing is left.
- Ticket gil along a chain (`bot_route.cpp` considerRides, important): fixed. A fare is offered only when gil covers `search.gil[node]` plus this fare. A ticket an earlier hop already used is not treated as still held.
- Whitegate boarding permit (`bot_route.cpp` ride table, nit): fixed. The Whitegate to Mhaura row is `RideNeed::Ferry`. Whitegate checks the ferry ticket and not the boarding permit.
- Ride option with ships off (`bot_route.cpp` routeRideOption, nit): fixed. The hook returns nothing when `moveShipsOn()` is false, so the event ends on option 0.
- Mhaura wait logged twice (`bot_route.cpp` runService, nit): fixed. `noted` is cleared when the hop changes, not when the bot walks from the hold point to the dock.
- Port Jeuno landings (`bot_route.cpp` ride table, nit): fixed. The four airship land points are the `onZoneIn` positions: San d'Oria `(-87, 12, 116)`, Bastok `(-50, 12, -116)`, Windurst `(16, 12, -117)`, Kazham `(-24, 12, 116)`.
