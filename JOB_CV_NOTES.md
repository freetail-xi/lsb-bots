# Job CV notes

Citizens can leave home for another city, stay a while, and walk back. `CITIZEN_TRAVEL` defaults to false. With it off, no new trip starts. A citizen already away walks home, then only wanders their own city. `settings/bots.lua` was not edited. Nothing was compiled here. The client was not launched.

## Settings

`settings/bots.lua.example:169-171`, read with `settingOr` (`bots.h:514-530`). A missing key keeps the default.

| key | default | |
| --- | --- | --- |
| `CITIZEN_TRAVEL` | false | `citizenTravelOn` `bots.h:515` |
| `CITIZEN_TRAVEL_HOURS` | 4 | real hours between one citizen's trips. 0 is treated as 4 (`bots.h:521-524`) |
| `CITIZEN_TRAVEL_MAX` | 3 | citizens of one home city who may be away at once. 0 lets none leave (`bots.h:528-530`) |

Home is still `CITIZEN_ZONE`, with `CITIZEN_JEUNO` of the highest citizen ids in Lower Jeuno (`citizenHomeZone`, `bot_citizen.cpp` `bindCitizenHomes`).

## When one leaves

`citizenTravelTick` (`bot_citizen.cpp:566`). The choice runs only when that citizen is due, and then at most once every 5 seconds (`bot_citizen.cpp:602-606`). Counting who is away and picking a town are inside that check. The walk after that is `routeToZone`, which already caps how many route searches start per think.

The first due time after login is `period * ((charId % 48) + 1) / 48`, where `period` is `CITIZEN_TRAVEL_HOURS` in seconds (`armDue`, `bot_citizen.cpp:536`). A char id whose remainder is 0 is the soonest, one 48th of the period. After they come home, the next trip is a full period later (`bot_citizen.cpp:684`).

`awayFrom` (`bot_citizen.cpp:500`) counts citizens of the same home zone whose trip is not idle. A logout or a map handoff erases that entry (`noteCitizenLogout`, `bot_citizen.cpp:846`), so a citizen who has left this process does not keep a slot. A new trip does not start at `CITIZEN_TRAVEL_MAX`. San d'Oria and Jeuno are counted apart, so one city does not fill the other's cap.

Towns (`kTowns`, `bot_citizen.cpp:429`): San d'Oria (Southern San d'Oria 230), Bastok (Bastok Markets 235), Windurst (Windurst Woods 241), Jeuno (Lower Jeuno 245), Selbina 248, Mhaura 249, Kazham 250, Norg 252, Rabao 247, Aht Urhgan (Whitegate 50), Adoulin (Western Adoulin 256). Their own home zone is skipped. A zone this process does not run is skipped (`zoneLocal`, `GetZone`).

Aht Urhgan needs a registered Whitegate home point and `MOVE_WARPS` on, indexes 65, 106, 107, 108 (`ahtAccess`, `bot_citizen.cpp:464`). Adoulin needs a registered Adoulin crystal and `MOVE_WARPS` on, indexes 44, 45, 109, 110 (`adoulinAccess`, `bot_citizen.cpp:474`). A boarding permit or a charter permit is not enough: the route graph has no ship edge. Those indexes are the ones in `kHome` (`bot_route.cpp`).

If nothing is open, the next try is 10 minutes later. If the route fails before they have left home, the next try is 20 minutes later. If it fails after they have left, they head home and, if that also fails, wait 5 minutes and try the walk home again. After 3 failed walks home the trip ends (`kBackGiveUp`, `bot_citizen.cpp:103`, checked at `bot_citizen.cpp:711`). They stand where they are, the slot is free, and the next login places them at home.

## How they move

`routeToZone(..., "citizen")` (`bot_citizen.cpp:665`). That is the same walk missions use: zone lines, and a home point, survival guide, or warp spell when `MOVE_WARPS` is on (which needs `MOVE_MISSIONS`, or `FRESH_START`). A rental chocobo still refuses a zone that does not allow a mount, inside that walker. An empty zone does not freeze that walk: `citizenTripActive` keeps a Go, Stay, or Back trip out of the idle stand (`bot_ai.cpp:11634` and `bot_ai.cpp:11936`).

An instant hop is refused while the trip name is `citizen`:

- `bot_route.cpp:3140` the "rest of the trip" teleport
- `bot_route.cpp:2578` the teleport after three failed hops
- `bot_route.cpp:2618` the one-zone instant hop

A nearer home point, survival guide, or warp spell is still taken. That is a menu or a cast, not a silent move. The route graph has no airship or ferry edge (those were left for a later movement stage), so an airship pass does not board a ship. A citizen who has the destination crystal registered, with `MOVE_WARPS` on, warps. Otherwise they walk zone lines. A walk that runs past `MOVE_HOP_MINUTES` fails like any other route, and they try to go home.

## While they are there

Arrival starts a stay of 10 to 20 real minutes (`bot_citizen.cpp:672`). Until then they use the same routine as home: walk to a named NPC, linger, emote, and sometimes sit (`beginLinger` with the visit flag, `bot_citizen.cpp:299`). The "sometimes walk home" branch is skipped on a visit, because `bot.home` is a coordinate in the home city (`bot_citizen.cpp:276-279`). Shop stalls they can already walk up to are still stops. They do not take the adventuring shop trip.

Then they walk home the same way.

## Chat

Canned `/say` while they are out of their home zone uses `kVisit` (`bot_citizen.cpp:83`, chosen in `speak` `bot_citizen.cpp:337`). Lines with `{group}` are used only when that city's cohort is switched on. The name comes from `cohortRows()` (`adventurerGroup`, `bot_citizen.cpp:315`), the same zone test as `cityGroupLine`. At home the old lines are unchanged.

The chat prompt gets one short fact, `citizenVisitNote` (`bot_citizen.cpp:877`), appended in `describe` (`bot_chat.cpp:1251`). That fact does not repeat the group sentence. `cityGroupLine` is still added when that cohort's switch is on. "Right now" uses the trip phase (`bot_chat.cpp:1122`): visiting, on the way to another city, or on the way home. A walk home that never arrived says they did not reach that city. The resident line is only added in the home zone (`bot_chat.cpp:1243`). The party brain adds the same fact when a citizen is on the roster (`bot_brain.cpp:647`). Citizens still do not take party orders.

## Switch off

`citizenTravelOn` false: no new trip is started, `citizenVisitNote` is empty, and `/say` stays on the home lines. A trip already running walks home first (phase Back, `bot_citizen.cpp:569`) and is dropped once they are in the home zone. If that walk fails three times, the trip ends the same way as any other stuck walk home. Outside home with no trip, they stand (`bot_citizen.cpp:1022`).

## Log lines

- `bots: <name> (citizen) visits <city>` when they arrive (`bot_citizen.cpp:678`). `<city>` is the short name in `kTowns` (San d'Oria, Bastok, Windurst, Jeuno, Selbina, Mhaura, Kazham, Norg, Rabao, Aht Urhgan, Adoulin).
- `bots: <name> (citizen) returns home` when they are back (`bot_citizen.cpp:683`). A trip that was already out when the switch turned off still logs this once they are home.
- `bots: <name> (citizen) stuck in <zone> after <n> failed walks home; ending the trip` when the walk home has failed 3 times (`bot_citizen.cpp:714`).

A route that cannot be walked still logs the existing `bots: <name> route failed: ...` from `failRoute`. That is not a visit.

## How to test alone

Copy the three settings into `settings/bots.lua`. Set `CITIZENS` to at least 2, `CITIZEN_TRAVEL` true, `CITIZEN_TRAVEL_HOURS` 1, `CITIZEN_TRAVEL_MAX` 2, `CITIZEN_ZONE` 230. Turn on `MOVE_MISSIONS` and `MOVE_WARPS` (or `FRESH_START`, which forces both). `HOMEPOINT_TELEPORT` must be 1, and `modules/init.txt` must not be loading the era home-point menu, or the warp option does not exist.

Stand a real player where citizens log in, in Southern San d'Oria. The lowest char ids are the citizens. Give one of them a registered home point in Bastok Markets, Windurst Woods, or Lower Jeuno, and enough gil for that warp (500 gil with no Rhapsody in White, same nation group is free). Restart the map.

The first departure is `(charId % 48 + 1) / 48` of an hour after login when hours is 1. A citizen whose char id modulo 48 is 0 starts after 75 seconds. The latest starts after the full hour. Then they walk to a crystal and warp. The server log shows `bots: <name> (citizen) visits <city>`. They wander that city for 10 to 20 minutes. Then `bots: <name> (citizen) returns home`.

With a real player inside 30 yalms in the city they are visiting, `/say` can be a visit line, including Keystone, Yamato, Famiglia, or Vanadiel's Harem when that cohort is on and that city is its home. A tell gets the same fact in the chat prompt.

`CITIZEN_TRAVEL` false and a restart: no `visits` line and no `returns home` line. Citizens stay in their own city and the old `/say` lines are the ones that play.

## What could not be confirmed

This tree was not compiled. Zone enum names are from the server's snake-to-Pascal generator and from names already used in this tree. Airship and ferry boarding is not a route edge yet, so Aht Urhgan and Adoulin are a home-point warp with `MOVE_WARPS` on, and the other towns are a zone-line walk or a home-point warp, not a ship.

## Review fixes

- Empty-zone idle (`bot_ai.cpp`): fixed. `citizenTripActive` is excluded from both idle stands, so a Go, Stay, or Back trip still reaches `citizenAct`.
- Trip kept after logout (`bot_citizen.cpp` `awayFrom`): fixed. `noteCitizenLogout` erases the trip and calls `endRoute` on logout and on a map handoff.
- Walk home retries forever (`bot_citizen.cpp` Back): fixed. After 3 failed walks home the trip is cleared, a stuck line is logged, and the next login places them at home.
- Switch off strands them (`bot_citizen.cpp`): fixed. A trip already out is set to Back and walked home, and dropped only once they are in the home zone.
- Visit prompt contradicts itself (`bot_chat.cpp`): fixed. The resident sentence is only added in the home zone, and the visit note no longer repeats the group sentence (`cityGroupLine` still adds it when that cohort is on).
- Group name ignores the cohort switch (`bot_citizen.cpp` `adventurerGroup`): fixed. The name comes from `cohortRows()` when that row is on and the zone is that cohort's city.
- Heading home described as leaving (`bot_chat.cpp`): fixed. `citizenTripPhase` uses "on the way home" for Back.
- Boarding permit sends them to Aht Urhgan (`bot_citizen.cpp` `ahtAccess`): fixed. Aht Urhgan and Adoulin need a registered home point, and only while `MOVE_WARPS` is on.
- Failed trip described as a visit (`bot_citizen.cpp` `citizenVisitNote`): fixed. `visitLogged` is set only on arrival, and a Back note that never arrived says they did not reach that city.
