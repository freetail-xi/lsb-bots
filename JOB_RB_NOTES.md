# Job RB notes

Nothing here was compiled. The manager compiles. `settings/bots.lua` was not edited. The server tree was not edited.

## 1. Boarding

**Cause.** A player boards when `Ship::enter` (Departing) calls `TransportDepart`, which starts the dock's transport event only for a character whose trigger-area flag is set. `CheckTriggerAreas` sets that flag, and it skips the character while the `ZoningIn` local var is set. It also ignores a point outside the cuboid. The ferry stand points were the ship model (`Selbina/Zone.lua` boundary 485, y up to 0.1; `Mhaura/Zone.lua` 493, same; Whitegate 569/570 and Nashmau 571, y up to 3.5). The wait used a flat distance, then `stand` stopped the walk, and `settle` wrote the mesh floor. That height sits on or above the cuboid ceiling, so the flag never stuck and the ship left them on the dock. The one boarded ride was an airship: those boxes have room around the stand point. Waiters already hold a ticket (`hasTicket` is required before the wait log), so this was not a missing ticket.

A second fall-off: a ferry or pirate zone has no zone line. A route that started there, or whose ride hop had already been cleared, took the rest-of-trip instant hop (`Ship Bound For Selbina Pirates -> Lower Jeuno`).

**Fix.**

- Ferry stand heights are the dock floor just under the cuboid lid: Selbina `0`, Mhaura `0.026`, Whitegate and Nashmau `3.389`. The bot walks there. Y is not written afterwards.
- Once the bot is standing inside the cuboid, `ZoningIn` is cleared so `CheckTriggerAreas` can set the boundary flag and run the Lua enter. `claimDock` does not move the bot and does not set the flag itself. Mhaura still waits off the shared berth until that boat's window.
- A bot already on a voyage zone, with no current ride hop, stands until the zone changes instead of searching or instant-hopping. The stand is capped at three voyage lengths from when `deckZone` was set, then the old fallback runs.

**Log lines.**

- `bots: <name> boards the <ship> toward <zone>` — already present, once, when the zone is the voyage. `bot_route.cpp:4009`.
- `bots: <name> missed the <ship> (<reason>)` — once per departure, a few seconds after `departAt`, only if the bot was already waiting before `departAt`, and not while the boarding cutscene is open or a zone change is pending. Reasons: `in an event`, `not in the boarding area`, `boarding did not start`.
- `bots: <name> lands in <zone>` — once, when a boarded ride hop arrives (`bot_route.cpp:4516`) or when a voyage that was being waited out zones to the port (`bot_route.cpp:4410`).

## 2. Citizen trips with no path

**Cause.** `pickTown` offered every town in `kTowns` that was loaded. The turn-back text is always `no path` (`bot_citizen.cpp` stamps that when the walk fails), and the city in the log is the destination. Kazham and Norg have no land route off Elshimo without `AIRSHIP_PASS_FOR_KAZHAM`. Mhaura is not a short walk from San d'Oria or Jeuno. Jeuno is not a short walk from Kazham. Those three destinations were being picked anyway. Whitegate was only offered for a registered crystal, so a citizen with a boarding permit and ferry fare still could not choose the ship.

**Fix.** `canVisit` is what `pickTown` uses. A home in another zone of the same city counts as that city's anchor first (any San d'Oria zone as Southern San d'Oria, and the same for Bastok, Windurst, and Jeuno). A land neighbour is always offered: San d'Oria–Bastok, either of those with Jeuno, Windurst–Jeuno, Windurst–Mhaura, Selbina–San d'Oria, Selbina–Bastok, Kazham–Norg, and Rabao to Bastok only. Farther cities are added only when the character holds the crossing and ships are on: the Kazham airship pass, a round-trip ferry fare for Selbina–Mhaura (one `FERRY_TICKET` plus 100 gil, or 200 gil), a boarding permit plus that fare for Whitegate from Mhaura or Windurst, or the same with four legs from Selbina, or an already registered Whitegate or Adoulin crystal. A home that is not one of those cities keeps the old offer of every loaded gate-0 town. The pick is once per trip, not a search.

**Log lines.** Unchanged: `bots: <name> (citizen) turns back from <city> (no path)` when a walk still fails, and `bots: <name> (citizen) visits <city>` on a real arrival.

## 3. Walk gaps

**Handled.**

- Middle Delkfutt's Tower to Lower Jeuno. The porter cuboid (`Middle_Delkfutts_Tower/Zone.lua` area 1) is one yalm tall, y `-50` to `-49`, and the warp runs only when the cutscene option is 1. The old stand used a flat distance of 1, so Y left the slab, the area never started, and two waits later the hop was dropped for an instant hop to Jeuno. Y is clamped into the slab only when the bot is already within 2 yalms of it. A stacked floor drops the hop. `ZoningIn` is cleared so `CheckTriggerAreas` can start event 0. The existing exit row still sends option 1. Lower Delkfutt then uses its zone lines toward Jeuno.
- Heaven's Tower. No zone line. Area 1 plays event 41 and `setPos` into Windurst Walls (239). Exit row stand `(0, 0, -34)`. Arrival is the mesh point `guardWalk` aims at, within 0.9 yalms. x/z is set onto the stand only when that point is still outside the 2x2 cuboid. The same 2 yalm Y rule as the porter. Area 2 is an internal floor warp and is not an exit.
- Ship Bound For Selbina Pirates to Lower Jeuno. Same voyage wait as item 1 (`bot_route.cpp:4401`). The pirate deck is `voyageAlt` of the Mhaura ferry. The bot stands through the landing, logs `lands in`, and the route continues from Selbina. It is not an instant hop.

**Staying instant.** No edge was added for these. A player route does not exist for a character who lacks the key item, and a fake line would skip that check.

- Tavnazian Safehold to Lower Jeuno. The island only lines to Lufaise, Misareaux, Sealion's Den, and Phomiuna. There is no ship to Jeuno.
- Beaucedine Glacier to Aht Urhgan Whitegate. No land link. The Mhaura ferry edge is already in the graph for a character who holds a boarding permit. Without the permit the gap stays an instant hop.
- Sea Serpent Grotto. Zone lines only to Yuhtunga and Norg. The continent is the Kazham airship, which needs `AIRSHIP_PASS_FOR_KAZHAM`. The census line did not name a destination. It stays instant.

## Review fixes

- Mhaura miss log (`bot_route.cpp`): fixed. The check runs for every port, including after Mhaura's `waitOutside` turns true at `departAt`, and it runs before the bot walks off the berth.
- Kazham pass with ships off (`bot_citizen.cpp`): fixed. Both pass branches require `moveShipsOn()`, same as the ferry branches.
- Unlisted home (`bot_citizen.cpp`): fixed. San d'Oria, Bastok, Windurst, and Jeuno zones map to that city's anchor before `landNeighbor`. Any other home keeps the old gate-0 offer.
- `ferryFare` (`bot_citizen.cpp`): fixed. Only `FERRY_TICKET` counts. The round trip needs 100 gil per boat leg each way, minus one leg when that ticket is already held. Selbina to Whitegate is four legs.
- Heaven's Tower stand (`bot_route.cpp`): fixed. Arrival is the mesh point `guardWalk` aims at, within 0.9 yalms, and x/z is set onto the stand only if that point is still outside the 2x2 cuboid.
- Porter and tower Y (`bot_route.cpp`): fixed. Y is pulled into the slab only when the bot is already within 2 yalms of it. A lower floor drops the hop.
- Deck wait (`bot_route.cpp`): fixed. The wait is capped at three voyage lengths from when `deckZone` was set, then the old fallback runs.
- `claimDock` (`bot_route.cpp`): fixed. The stand is the dock floor just under the cuboid lid, Y is never written, and the flag is left for `CheckTriggerAreas` so the Lua enter runs.
- Miss reasons (`bot_route.cpp`): fixed. A miss is logged only when the bot was already waiting before `departAt`, bots with `requestedZoneChange` are skipped, and the unreachable `no ticket` reason is gone.
