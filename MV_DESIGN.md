# MV design: bots travel like players (2026-11-27)

Design only. No C++ in this job. The owner’s decision: bots should move the way players do, and the change can land in stages, so some callers of the instant move stay instant until a later stage.

Today `travel` (`bot_ai.cpp:6281-6338`) writes `loc.p` and `loc.destination`, sets `status` to Disappear and `requestedZoneChange` (or `queueHandoff` when the destination zone belongs to another map process, `6304-6317`). The comment at `6278-6280` is the same request `setPos` makes. It does not walk to a zone line and it does not cast a spell. A bot is a `CCharEntity` on the map. It never sends the client zone-line packet. A player-like crossing is a real walk to the line, then the same fields that packet writes.

`think` runs once per online bot (`bot_module.cpp:1084`) on `kLogicUpdateInterval`, which is 400 ms (`map_constants.h:44-50` in `/home/cocien/src/server-ref`). The scheduler starts when a real player zones in (`bot_module.cpp:618-630`). The example cap is `MAX_ONLINE = 36` (`settings/bots.lua.example:12`), plus `KEY_BOTS_ONLINE = 25` and `JP_BOTS_ONLINE = 18` when those switches are on (`129-133`). Rates in section 2 that say “~500 bots” are scaled to the figure in the job brief and are marked ASSUMPTION. At the example cap the general-pool rates shrink by about 36/500. Mission rates follow the key and JP counts, not the 500.

There is no `zonelines` SQL table. Lines live in `data/zones/*/zone.yaml` and are loaded by `CZone::LoadZoneLines` (`zone.cpp:351-372`).

---

## 1. How a player changes zone

Every scripted warp ends in one of two C++ paths. `player:setPos(x, y, z, rot, zoneId)` sets `loc.destination`, Disappear, and `requestedZoneChange` (`lua_base_entity.cpp:3649-3673`). `player:warp()` sets `requestedWarp = Warp` (`3695-3705`). The zone tick (`zone_entities.cpp:2134-2190`) calls `charutils::HomePoint` when `requestedWarp` is set (`2166-2176`, `charutils.cpp:6965-7006`) and `charutils::SendToZone` otherwise (`2180-2188`, `charutils.cpp:6853`). `HomePoint` copies `profile.home_point` and, when the request is `HomePoint` and the character is dead, fills HP/MP and clears weakness (`6976-6994`). `player:teleport()` only pushes an in-zone `WPOS` packet (`lua_base_entity.cpp:3722-3746`). A fifth argument to `setPos` is what changes zone.

| Way | Client trigger | Requirements | Server code |
|---|---|---|---|
| Zone line | Packet `0x005E` `GP_CLI_COMMAND_MAPRECT`. `RectID` is the 4-character tag (`0x05e_maprect.cpp:162-163`) | Within 40 yalms of the line origin (`318-327`). Not Monstrosity (`311-314`). Destination zone has an IP and port (`330-337`) and is under the player cap (`340-343`). A rental chocobo (`Mounted`, subpower 0) cannot enter a zone whose misc mask lacks `Mount` (`346-350`) | `GetZoneLine` (`zone.cpp:325-328`). Destination and spawn come from the line (`0x05e_maprect.cpp:365-366`). `nextSpawnPosition` spreads arrivals across 8 slots (`zone.cpp:331-348`). Then `requestedZoneChange` (`0x05e_maprect.cpp:396`) |
| Mog house, in | Same packet, tag prefix `zmr` or `zms` (`167-168`). Example `zmr4` in Port San d’Oria (`data/zones/port_san_doria/zone.yaml:18-23`) | Normal status. The yaml `to:` is ignored for the zone id | `m_moghouseID = character id`, destination stays the current zone (`353-361`) |
| Mog house, out | Same packet, tag `zmrq` (`165`) | Exit mode 0: zone entered from. Modes 1–4: another area of the same city, and the matching `mhflag` bit, except Adoulin which is always allowed (`246-252`). Modes 125/126: other floor, needs `mhflag & 0x20` and `ENABLE_MOG_HOUSE_2F` (`237`, `277-291`). Mode 127: Mog Garden if `ENABLE_MOG_GARDEN` (`182-188`, `230-231`) | `0x05e_maprect.cpp:175-299` |
| Home Point warp | NPC event. Menu bits: 1 set homepoint, 2 teleport, 3 same zone (`homepoint.lua:133-143`) | `main.HOMEPOINT_TELEPORT == 1` or the crystal shows and warps stay disabled (`190-192`). Destination bit set via `hasTeleport(HOMEPOINT, index % 32, floor(index / 32))` (`173-178`). Gil in the cost table below. First touch of an index calls `addTeleport` (`200-201`) | Cross-zone: `setPos` of `homepointData[index].dest` (`180-181`). Same-zone option deletes gil and does not `setPos`; the comment says the client moves the player (`164-167`). Set homepoint is `setHomePoint()` (`286-287` in the same file) |
| Home Point, pre-SoA era module | The module replaces `xi.homepoint.onTrigger` (`modules/era/lua/globals/homepoint.lua:55-58`) | Module gate is `xi.pre(xi.expansion.SOA)` (`8`). The menu is “set this as my homepoint” or cancel (`19-39`). No teleport option | `setHomePoint()` only when the player is within 6 yalms (`23-25`) |
| Survival Guide | NPC event 8500 (`survival_guide.lua:100`, finish `151-154`) | First click registers `addTeleport(SURVIVAL, …)` and returns without a menu (`26-35`). Later clicks require `hasTeleport` for the destination (`182-184`), a different zone (`172-174`), menu id ≤ 97 (`161-163`), and ≤ 6 yalms from the NPC (`177-179`) | `setPos(guide.posX, guide.posY, guide.posZ, guide.posRot, guide.zoneId)` (`236`). Coordinates are `survival.survivalGuides` in `scripts/globals/teleports/survival_guide_map.lua` |
| Outpost / conquest teleporter | City NPC event, then status `TELEPORT` with power `OUTPOST`. The warp runs when the effect ends (`scripts/effects/teleport.lua:32-34` → `xi.teleport.toOutpost`) | `canTeleportToOutpost`: region row exists, main level ≥ `outpost.lvl`, and `hasOutpost` (`conquest.lua:1202-1211`). `hasOutpost` is `hasTeleport(nation, region + 5)`, earned by finishing a supply run (`1602-1619` was not re-read; the bit test is `257-258`). `UNLOCK_OUTPOST_WARPS == 2` treats every region as unlocked; `== 1` unlocks through Elshimo Uplands (`261-265`) | `outpostDestinations` (`teleports.lua:283-303`), then `setPos`. Fee below |
| Teleport / Warp / Escape / Recall / Retrace | Packet `0x001A` cast. The spell script calls `useTeleportSpell` (`scripts/actions/spells/black/warp.lua:12-13` and the same helper for the family) | Target is a PC and not mounted (`enhancing_teleport.lua:41-47`). Gate-crystal key item when the row has one (`50-53`). Retrace also needs a campaign allegiance (`55-58`). Job and level come from `spell_list.jobs`, copied onto job index 1 (`spell.cpp:507-513`) | Applies status `TELEPORT` for 3 or 4 seconds (`enhancing_teleport.lua:60`). On expiry (`scripts/effects/teleport.lua:28-44`): Warp and Warp II call `player:warp()` (homepoint, no revive unless the warp request is the death homepoint). Escape uses `escapeDestinations`. Retrace uses `toAlliedNation`. Anything else uses `xi.teleport.to` and `xi.teleport.destination` (`teleports.lua:111-118`) |
| Scroll of Instant Warp | Item 4181 use (`scripts/items/scroll_of_instant_warp.lua:1-14`) | `onItemCheck` returns 0 | Same `TELEPORT` / `WARP` status, 3 seconds, so expiry calls `player:warp()` |
| Death homepoint | Packet `0x001A` action `HomepointMenu` (`0x01a_action.cpp:379-388`) | Not Monstrosity (that path is a different menu, `381-384`) | `requestedWarp = HomePoint`, then `HomePoint` with revive |
| Raise, accept | Packet `0x001A` `RaiseMenu` (`396`) | `m_hasRaise` | `Raise()` in place. This does not change zone |
| Tractor, accept | Packet `0x001A` `TractorMenu` | A tractor point was stored | Same zone, new position, `requestedZoneChange`. Not a zone change. Listed so a later job does not treat it as one |
| Airship, San d’Oria–Jeuno | Standing in dock boundary 369 when the run departs. `TransportDepart` (`ship.cpp:132-139`) fires the zone’s `onTransportEvent` | Key item `AIRSHIP_PASS` (`scripts/zones/Port_San_dOria/Zone.lua:41-46`). Pass is bought from Derrick in Lower Jeuno, event 230 option 10, 500,000 gil (`scripts/zones/Lower_Jeuno/npcs/Derrick.lua:12-26`) | Event 700 `setPos(0, 0, 0, 0, 223)` (`Zone.lua:53-55`), zone 223 being the airship zone. The ship zone’s own event zones the player into the arrival port. Schedule below |
| Ferry, manaclipper, barge | Same `TransportDepart` / `onTransportEvent` path | Schedules in `scripts/globals/transport.lua:50-80` and in each dock zone’s `transport:` block. Ticket NPCs were not re-read for this design. The stage that adds a ferry edge reads that dock’s `Zone.lua` before boarding | The dock script `setPos`s onto the voyage zone. The voyage zone `setPos`s to the arrival dock |
| Chocobo rental | Renter NPC event, option 0 (`rental_chocobo.lua:205-208`) | Key item `CHOCOBO_LICENSE`, not holding `GLADIATORIAL_WRIT_OF_SUMMONS`, main level ≥ the zone’s `levelReq` (`172-177`). Past zones also need WotG mission Back to the Beginning (`177`). Licence is the quest reward (`scripts/quests/jeuno/Chocobos_Wounds.lua:13-16`), offered at main level ≥ 20 (`22-23`) | Price below. Finish applies `MOUNTED` and, when the row has a `pos`, `setPos`s into the adjacent field (`250-258`). Field renters have `pos = nil` and stay in the zone. Digging (`0x001A` Dig) does not set a destination |
| Self-unstuck | Packet `0x00F0` | Setting `map.SELF_UNSTUCK_ENABLED` and the cooldown var unset. The handler was not re-read line by line; the explore pass named `0x0f0_rescue.cpp:39-56`. Treat the line range as unchecked until the implementing job opens it | Sets `requestedWarp = HomePoint` |

### Home Point cost

`getCost` (`homepoint.lua:145-154`): 0 gil when source and destination share a non-zero `group`. Otherwise `(500 * dest.fee) / (5 if the player has Rhapsody in White else 1)`.

| Group | Crystals (from `homepointData`, `homepoint.lua:7-131`) | Cross-group cost, fee 1 | Fee 2 |
|---|---|---|---|
| 1 | San d’Oria | 500 gil, or 100 with Rhapsody in White | — |
| 2 | Bastok, Metalworks | 500 / 100 | — |
| 3 | Windurst | 500 / 100 | — |
| 4 | Jeuno (Ru’Lude, Upper, Lower, Port) | 500 / 100 | — |
| 5 | Adoulin | 500 / 100 | — |
| 6 | Tavnazian Safehold | 500 / 100 | — |
| 7 | Aht Urhgan Whitegate | 500 / 100 | — |
| 8 | Norg | 500 / 100 | — |
| 9 | Rabao | 500 / 100 | — |
| 0 | Everywhere else, including Kazham, Mhaura, Selbina, Nashmau, and the field and dungeon crystals | 500 / 100 | 1000 / 200 |

Index 67, Al Zahbi, is `{0, 0, 0, 0, AL_ZAHBI}` and the comment says it does not exist (`homepoint.lua:67`). A planner skips a destination whose x and z are both 0, the same refusal `travel` already makes (`bot_ai.cpp:6284-6287`).

ASSUMPTION: whether `modules/era` is loaded on the running server was not checked. If that override is active, Home Point teleport is not a player path and must not be a bot edge. Survival Guides have no matching override under `modules/era` (search of that tree found none). Whether those NPCs are spawned on an era install was not checked.

### Survival Guide cost

(`survival_guide.lua:186-228`)

| Payment | Cost | Notes |
|---|---|---|
| Gil | 1000 | `delGil` when the player has enough (`225-227`) |
| Valor points | 50 | Option bit at shift 8 (`206-214`) |
| Rhapsody in White | Both costs divided by 5, `math.floor` (`200-202`) | 200 gil or 10 tabs |
| Tutorial | Free, once | Char var `TutorialBypass == 2`, then set to 3 (`192`, `217-220`) |
| All mog tablets | Would be free | `allMogTabletsFound` is hardcoded `false` (`193`). That path never runs |

### Outpost fee and level

`outpostFee` (`conquest.lua:1189-1199`): the table fee when your nation owns the region, else `fee * 3`. 0 when `hasOutpost` is false. Row samples (`234-255`): Ronfaure level 10, fee 100; Norvallen level 15, fee 150; Fauregandi level 35, fee 350; Valdeaunia level 40, fee 400; Vollbow level 50, fee 500; Tu’Lia level 70, fee 500, no supply key item. City option that pays gil and the option that pays `fee / 10` conquest points both end in the same effect (`1830-1856` was not re-read; the effect expiry that actually zones is `teleport.lua:32-34`).

### Teleport spells

Job byte 0 of `spell_list.jobs` is WAR, because the loader copies the blob to `jobs[1]` (`spell.cpp:507-512`). `castTime` is milliseconds (`spell.cpp:519`).

| Spell | Id | Job / level from the blob | MP | Cast | Recast | Expiry goes to | Extra |
|---|---|---|---|---|---|---|---|
| Warp | 261 | BLM 17 (`spell_list.sql:430`, blob `0x00000011`) | 100 | 4000 ms | 10000 ms | Homepoint via `player:warp()` | No key item. Effect 3 s (`enhancing_teleport.lua:33`) |
| Warp II | 262 | BLM 40 (`431`, `0x00000028`) | 150 | 5000 ms | 10000 ms | Same homepoint | Effect 3 s |
| Escape | 263 | BLM 29 (`432`, `0x0000001D`) | 125 | 15000 ms | 60000 ms | `escapeDestinations` | Effect 4 s |
| Teleport-Holla, Dem, Mea | 122, 123, 124 | WHM 36 (`291-293`, `0x00002400`) | 75 | 20000 ms | 10000 ms | `xi.teleport.destination` (`teleports.lua:113-117`) | Matching gate-crystal key item |
| Teleport-Yhoat, Altep | 120, 121 | WHM 38 (`289-290`, `0x00002600`) | 100 | 20000 ms | 10000 ms | Same table | Key item. Content tag `ROTZ` |
| Teleport-Vahzl | 139 | WHM 42 (`308`, `0x00002A00`) | 100 | 20000 ms | 10000 ms | Same table | Key item |
| Recall-Jugner, Pashh, Meriph | 81, 82, 83 | WHM 53 (`250-252`, `0x00003500`) | 125 | 20000 ms | 10000 ms | Same table | Gate crystal. Content tag `WOTG` |
| Retrace | 241 | BLM 55 (`410`, `0x00000037`) | 150 | 5000 ms | 10000 ms | Allied nation | Campaign allegiance. Content tag `WOTG` |

Scrolls that teach a spell do not zone. The implementing job does not grant key items or spells from the planner. A bot casts only what `CanUseSpellWith` already allows (`spell.h:1317`).

### Chocobo price and where the rental zones

`getPrice` (`rental_chocobo.lua:80-92`): base 50, or 100 when `premiumCost`. Add `level * (2 if premium else 1)`. Then add 5% of that per recent sale in the zone. Past zones charge Allied Notes (`236-241`). Under level 20 the ride is 15 minutes (`213`). At 20 and above it is 30 minutes plus the `CHOCOBO_RIDING_TIME` mod (`229-230`). `FREE_CHOCOPASS` is only the three starter cities, price 0, duration 180 (`122-136`). `CHOCOBO_TICKET` needs level 20, the licence, and a present-day zone (`137-149`).

City rentals that `setPos` into a field (`26-50`): Southern San d’Oria → West Ronfaure, Bastok Mines → South Gustaberg, Windurst Woods → East Sarutabaruta, Upper Jeuno → Batallia Downs, Lower Jeuno → Rolanberry Fields, Port Jeuno → Sauromugue Champaign, Rabao → Western Altepa, Kazham → Yuhtunga Jungle, Norg → Yuhtunga Jungle, Al Zahbi → Wajaom Woodlands. Field rows have `pos = nil`. After that, further travel is ordinary zone lines, still subject to the mount check.

### Airship clock

`cyclePosition` is seconds into the cycle (`ship_handler.cpp:40-43`). Port San d’Oria–Jeuno (`data/zones/port_san_doria/zone.yaml:25-54`): `every: 864`, `offset: 434`, boundary 369, voyage zone `san_doria_jeuno_airship`. Phases: arriving 23 s, docked 151 s, closing 4 s, then departing, which is when `TransportDepart` runs. Ferry intervals in `transport.lua:50-66` are 480 for the Mhaura–Selbina, Mhaura–Whitegate, and Whitegate–Nashmau clocks. Those numbers are the schedule source. This design does not convert them again.

### Other player warps, not in the six stages

These zone a player. None of them is a bot caller today, and none of the stages below adds them. The implementing job leaves them out until a bot activity needs that content.

| Way | Where it was confirmed | What gates it |
|---|---|---|
| Unity warp | Not re-read. Explore pass named `unity.lua` category 1, 100 accolades, `setPos` | A unity membership event |
| Waypoints | Not re-read. Explore pass named `waypoint.lua`, Kinetic Units, `setPos` | `GEOMAGNETRON`, first visit `addTeleport(WAYPOINT)` |
| Past maws | Not re-read | `ENABLE_WOTG`, and a feather for the first present-era maw |
| Abyssea maws | Not re-read | `ENABLE_ABYSSEA`, level 30 |
| Dynamis | Not re-read on the server. Bot side refuses `travel` into Dynamis and walks the markings (`bot_ai.cpp:4804`, `5064-5143`) | The markings menu `setPos`s in |
| Instances (assault, Nyzul, and any `xi.instance` zone) | Not re-read | The instance event `setPos` |
| Whitegate warp NPCs, runic portals, Einherjar zone line `z27u` | Not re-read | Separate key items and gil |

ASSUMPTION: those rows match the server. They are out of the route graph until a later job opens the file and cites it. They are listed so “every way” is not silently dropped.

---

## 2. Where bots change zone today

`travel` is the only instant zone-to-zone move in the module. Grep of `travel(` in `/home/cocien/src/lsb-bots-job-mx` finds the definition and the 22 calls below. Logout does not call it. Death does not call it: the bot sends `HomepointMenu` (`bot_ai.cpp:6834`), which is the player packet in section 1.

Guards on every call: refuse the origin (`6284-6287`); `refuseEvent` blocks Sky, Sea, and Dynamis, and Dynamis stays refused even when that switch is on (`6290-6296`); `bazaarHoldZone` defers one zone change until the priced bazaar is cleared (`bot_shop.cpp:2195-2213`, replay at `bot_ai.cpp:6772`); `zoneLoopBlocked` refuses the fifth different destination in 30 seconds and holds for 60 seconds (`bot_ai.cpp:715-762`).

| Call | What it is for | When it zones | Switch, default | ~500 bots in an hour |
|---|---|---|---|---|
| `follow` `bot_ai.cpp:808` | Party or alliance follow, including a leader who entered Sky or Sea when that switch allows it | Leader’s zone differs (`798`). Same zone never calls `travel` | `SKY` / `SEA` / `DYNAMIS` default false (`settings/bots.lua.example:125-127`). `refuseEvent` also blocks non-key bots when `KEY_BOTS` is on | ASSUMPTION: on the order of one per member per leader zone change. Tens to a few hundred if many parties move. 0 into Sky, Sea, or Dynamis while those switches are off |
| `seekPrey` `2170` and `2223` | Solo hunt under `SOLO_BELOW`, resume a spot or pick a new one | `2221` zones only when the picked camp is another zone. Same zone uses `walkTo` (`2230`) | `SOLO_BELOW` default 10 (`lua:32`). Unpartied, in a starting area (`2152-2155`). Move clock `kPreyMove` is 2 minutes (`bot_ai.cpp:105`). The dry clock is `kPreyDry`, 60 s (`104`) | ASSUMPTION: low tens. Only bots under level 10, and only when this zone has no fitting camp |
| `roamStarting` `3887` and `3934` | The same hunt inside `runSolo`, without the `SOLO_BELOW` check (`3876`) | Same split as `seekPrey` | Called when `activityCamp == 0xFFFF` and the bot is already in a starter zone (`4007-4009`) | ASSUMPTION: the same small set of bots, not a second population |
| `goToSpot` `3567` | Solo camp, material farm, gather, or a town errand already chosen | `getZone() != spot.zone` (`3560`). Same zone walks (`3570`) | The activity has to be running. Unloaded zone aborts (`3562-3564`). Idle bots in an empty zone never reach it (`bot_module.cpp:1075`, `active`) | ASSUMPTION: tens to low hundreds among bots that are in a player zone or solo-active. Most of a 500-bot pool stands idle because `ACTIVE_EVERYWHERE` defaults false (`lua:22`) |
| `approachDynamis` `5120` | Walk to the Trail Markings. This call is the entry zone only (`5118-5126`). Dynamis itself is refused inside `travel` | Not yet in `gate->entry` | `DYNAMIS` default false. Needs a real ally already inside, or `KEY_ALLIANCE` with no real player (`5095-5103`), plus a Prismatic Hourglass (`5105`) | 0 at the default. If on, once per bot per entry, then `walkTo` |
| Bazaar replay `6772` | The zone change `bazaarHoldZone` postponed | Prices are cleared | `BAZAAR` default false (`lua:74` area; the hold itself no-ops when `gPriced` is empty, `bot_shop.cpp:2197-2198`) | 0 at the default. Otherwise one replay per deferred `travel` |
| Recruit yank `7682` | A party member still in the wrong zone for the camp being recruited | `getZone() != rec->zone`, not engaged, not dead, not in an event (`7668-7672`) | Skipped while `returnUntil` is set, while a mission holds the bot, and in split mode when the camp zone is not local (`7679`) | ASSUMPTION: tens to low hundreds. One yank per member who logged in or was recruited away from the camp zone |
| Camp leader `7762` | Head-out to a new camp, or the wipe return | `returnCamp` zone differs | `returnUntil` is set by `startHeadOut` (`2064`) or `startReturn` (`1318`). Cap `kReturnCap` is 10 minutes (`121`) | ASSUMPTION: tens. `pickTableCamp` prefers the current zone (travel rank 0, `1812-1819`) |
| Camp member, split `7772` | A member whose camp is on another map process | Leader is not in the camp zone and not in this zone, and `!zoneLocal` | `splitMode()` only | 0 unless the pool is split across map processes |
| `goTo` `bot_mission.cpp:737` | Nation mission 1-1 through 1-3 | `getZone() !=` the step zone (`733`). Same zone walks (`757-760`) | `MISSIONS` default false (`bots.h:186`, `lua:143`). Needs key or JP bots. A new trip is looked up every `MISSION_CHECK_SECONDS`, default 30 (`bots.h:205`) | 0 at the default. If on, a handful of zone changes per active mission bot per hour. The 1-1 that finishes in seconds (`JOB_MX_NOTES.md:29`) is this call |
| `walkZoneIn` `bot_mission.cpp:1229` | A mission step whose cutscene is `onZoneIn`, including a bot already in that zone (`1223-1229`) | The first attempt always `travel`s. There is no same-zone check | Same `MISSIONS` gate | A subset of mission steps. 0 at the default |
| Starter job `bot_module.cpp:1064` | A job under `SOLO_BELOW` that is not in a starting area | `toStarter` (`1054-1058`) | Set from `markJobChange` and from leveling the support job. `JOB_CHANGE` default true, `JOB_CHANGE_MINUTES` 120 (`lua:36-37`) | ASSUMPTION: a few per hour at 500. Most job changes are not under level 10 |
| `balance` `bot_module.cpp:2274` | Fill a real player’s zone up to `BOTS_PER_PLAYER_ZONE` | One online bot in an empty zone, level within `LEVEL_WINDOW` | Every `kBalanceInterval` 30 s (`bot_module.cpp:51`, `926-929`). Default 10 bots per player zone (`lua:24`); 0 disables (`2173-2176`). Login uses `placeAt` (`2254`), which is not `travel` | ASSUMPTION: a few per underfilled zone per 30 s until the zone is full, then about 0 |
| Fishing `bot_trade.cpp:2416` | A fishing spot | Trip zone differs (`2412`) | `ACTIVITIES` default true (`lua:58`). Trip length `kTradeTrip` 15 minutes inside a 30 minute activity | ASSUMPTION: tens. One `travel` per trip that starts in another zone |
| Crafting `bot_trade.cpp:2877` | A guild | Guild zone differs (`2873`) | Same activity gate. `CRAFT_GUIDE` default false | ASSUMPTION: tens, often a city from a field |
| Shop `bot_shop.cpp:886` | An NPC vendor | Shop zone differs (`882`) | `SHOPPING` default false (`bot_shop.cpp:78`, `lua:53`) | About 0 at the default. If on, ASSUMPTION low tens, only when something is missing |
| Bazaar sit `bot_shop.cpp:1954` | A Jeuno bazaar row | `activitySpot` zone differs (`1948`) | `BAZAAR` default false | 0 at the default. If on, one trip to Jeuno per sit |
| Hourglass unlock `bot_hourglass.cpp:528` | Xarcabard zone-in cutscene 13. Same zone on purpose (`522-523`) | Phase Unlock and not yet `entered` | `DYNA_HOURGLASS` default false. Needs `KEY_BOTS` and `DYNAMIS` (`bots.h:100`). Level 75. At once default 2 | 0 at the default |
| Hourglass step `542` | City Trail Markings or a goblin vendor | Zone differs (`536`) | Same switch. One retry via `hops` (`480-494`) | Same cap of 2 errands |
| Auction `bot_auction.cpp:1406` | An auction-house counter | Not in that city, and `loc.destination` is not already it (`1392-1396`) | `AH_ENABLED` default false (`lua:81`). Start cap `AH_TRIPS_PER_MINUTE` default 4 (`lua:92`) | 0 at the default. If on, the ceiling is 4 starts a minute. ASSUMPTION: that ceiling is not the typical rate |

### What already walks

| Piece | Behavior | Lines |
|---|---|---|
| `goTo` | Different zone: `travel` once, stamp `leftAt`. Same zone: `walkTo` within `kStand` 4 yalms. While zoning, still moving; after `kEventWait` (30 s) one retry, then `stopTrip` “no path” | `bot_mission.cpp:715-767`, constants `57-60` |
| `follow`, same zone | Farther than `kRegroupDistance` 50 yalms: `PathFind->WarpTo` 3 yalms behind the leader, then snap onto the navmesh if that point is more than 1 yalm off. Closer: `moveToward` within 3 yalms | `bot_ai.cpp:88-89`, `812-824` |
| `follow`, mission owns the bot | Returns without moving when this bot’s trip act is not Follow (`772-776`) | |
| `walkTo` | With `PATH_GUARD` false (the default, `bot_move.cpp:333`, `lua:114`): straight `moveToward` (`bot_ai.cpp:6261-6264`). With it on: `guardWalk` | `6255-6269` |
| `guardWalk` | Navmesh query when the destination changes, not every tick (`bot_move.cpp:425-426`). A point with no mesh within 5 yalms is dropped. Stuck: 15 s with under 2 yalms of progress (`kStuckGain` 2, `kStuckWindow` 15 s, `183-184`), one repath, then give up (`535-559`) | |
| Dynamis last yards | After the entry-zone `travel`, `walkTo` the markings (`5123-5126`) | |
| `neighborZones` | Four field zones per starter city. Used to prefer a nearby camp. It is not a path | `bot_ai.cpp:1447-1477` |
| Jeuno line points | `nearLine` rejects a bazaar spot within 12 yalms of a line. It does not move anyone | `bot_shop.cpp:1136-1146`, `1440-1452` |

The 50-yalm `WarpTo` is an instant reposition inside one zone. It is not a zone change. Section 4 leaves it on `WarpTo`.

---

## 3. Route planner

One planner, used by whichever stage switch is on. Callers whose switch is off keep calling `travel`.

### What a route is

A route is a list of hops. Each hop is one of:

| Hop | What the bot does | When it is legal |
|---|---|---|
| Walk | `guardWalk` to a point in the current zone. The route walker calls `guardWalk` directly, so a move switch does not depend on `PATH_GUARD`. City courtesy (walk speed near a real player) stays behind `PATH_GUARD` | The point is on the zone’s navmesh, or the zone has no mesh and the existing straight-line fallback applies (`bot_ai.cpp:574-575`) |
| Zone line | Walk to within 40 yalms of that line’s origin, then write the fields `0x05E` writes: `loc.destination`, `loc.p = nextSpawnPosition()`, `requestedZoneChange`, pet persist (`0x05e_maprect.cpp:365-366`, `396-401`). Run `zoneLoopBlocked` first | The line exists, the destination zone is loaded, the mount check would pass, and the bot is inside 40 yalms |
| Home Point | Walk to that crystal, run the stock menu’s teleport option, pay `getCost` | Stock `onTrigger` (era override off), `HOMEPOINT_TELEPORT == 1`, bit set, gil enough, destination not the 0,0 Al Zahbi row |
| Survival Guide | Walk to the guide, event 8500 option teleport, pay gil (valor stays unused) | Bit set, another zone, gil enough. No era override was found |
| Warp spell | Cast Warp or Warp II the way a player casts, then the effect expiry homepoints | `CanUseSpellWith` for the bot’s job and level, 100 or 150 MP, not mounted |
| Chocobo | Walk to the renter, pay, take the `setPos` into the field when the row has one, then walk mounted | Stage 6 only. Licence, level, gil or Allied Notes |
| Ship or ferry | Walk into the dock boundary and wait for `Departing` | Stage 6 only. The key item or ticket that dock’s script checks |

A hop’s zone change is the line or the menu the player would use. It is not `travel` to the errand’s final coordinates. The bot still appears where a player appears: the line’s spawn slots, the crystal’s `dest`, the homepoint, the dock.

Mog-house tags (`zmr` / `zms` prefix, and the exit tag `zmrq`) are not travel edges. They enter or leave a mog house (`0x05e_maprect.cpp:165-168`).

### Cheapest

Cheapest means fewest expected seconds. Gil is a filter: an edge the bot cannot pay is absent. When two routes are within 60 seconds of each other, take the one that spends less gil. ASSUMPTION: 60 seconds is the tie band. It is a proposed constant, `bots.MOVE_TIE_SECONDS`, default 60.

| Edge | Seconds |
|---|---|
| Walk | Navmesh length from the bot, or from the arrival point of the hop that entered this zone, to the exit point, divided by the speed `moveToward` is already using for that bot. Computed in the current zone only |
| Zone line | 10 s flat for the zone change, plus the walk to the line. ASSUMPTION: 10 s is a stand-in for the zone tick. Not measured |
| Home Point or Survival Guide | The walk to the NPC in this zone, plus 10 s. The menu itself is one event, the same shape missions already run |
| Warp spell | Cast time from `spell_list` (4 s or 5 s) plus the 3 s effect (`enhancing_teleport.lua:33`), plus 10 s, and the route then continues from the homepoint. Useless when the homepoint is not closer to the goal |
| Ship | Seconds until the next `Departing` phase on that run’s clock, plus the voyage, plus the walks to the dock and away from the arrival. A wait longer than the hop cap drops the edge |
| Chocobo | Walk to the renter, the rental `setPos` when it has a field landing, then mounted walks. Mounted speed is whatever the `MOUNTED` effect already applies. A zone line into a non-mount zone is not an edge while mounted |

Aggro is not a second graph. A field edge stays. If the bot dies, section 5 runs. ASSUMPTION: building a mob-level map of every zone is a later job. The camp table’s level bands (`bot_camps_data.h`) are a camp picker, not a danger map, and the planner does not read them as one.

### Unlocks, earned the way a player earns them

Nothing in the planner calls `addTeleport`, `addKeyItem`, or `addSpell` except by running the script a player would run.

| Unlock | How the bot earns it | When |
|---|---|---|
| Home Point bit | Walk within `kStand` (4 yalms, `bot_mission.cpp:58`) of a crystal whose bit is unset and talk. Stock `onTrigger` calls `addTeleport` on that first talk (`homepoint.lua:200-201`) and does not warp. 4 yalms is inside the 6-yalm check Survival Guides use, and inside the era menu’s 6-yalm check | Stage 2, and only while a stage-1-or-later walk is already in progress. A detour that adds more than 2 minutes to the current hop is skipped. ASSUMPTION: 2 minutes is `bots.MOVE_DETOUR_MINUTES`, default 2 |
| Survival Guide bit | Same detour. First `onTrigger` registers and returns (`survival_guide.lua:26-35`) | Same stage |
| Death homepoint | Not taken as a side effect of registering a bit. Option 1 / the era menu’s only option sets it | Open question 2 |
| Chocobo licence | The quest Chocobo’s Wounds, level ≥ 20, reward key item (`Chocobos_Wounds.lua:13-23`). A real errand with the mission event runner, not a grant | Stage 6, once per bot, and only when a route would have used a chocobo |
| Airship pass | Derrick, 500,000 gil (`Derrick.lua:21-26`), and only when the bot’s gil after the purchase stays above the auction reserve pattern is not assumed. The bot pays if it has 500,000 gil | Stage 6. Open question 4 if that gil should be spent at all |
| Gate crystals, Rhapsody in White, outpost supply runs | Not granted. An edge exists when the character already has the key item or the teleport bit | Outposts are stage 6 and only for bits the bot already holds |

Rhapsody in White is a Seekers key item. Bots that never do that mission pay the full Home Point and Survival Guide prices. The planner reads `hasKeyItem` at plan time. It does not assume the key item is absent.

### Precomputed vs live

| Built once, when the first move switch turns a plan on | Built when an errand starts |
|---|---|
| Directed zone graph from the lines already loaded by `LoadZoneLines` (`zone.cpp:351-372`). Public lookup today is `GetZoneLine(id)` only (`zone.h:182`). The list itself is `m_zoneLineList` (`zone.h:330`). The graph job adds a const walk of that list if none is public. Nodes are zone ids. An edge stores the tag, origin, destination zone, destination position, and scale. Mog prefixes are omitted. Same-zone lines are omitted | Which edges this bot may use: gil, teleport bits, job and level, key items, mounted, the ship’s current `cyclePosition` |
| Static nodes for Home Point indices `0-121` except 67, Survival Guide rows, chocobo rental rows, and transport docks, keyed by zone | Dijkstra from the current zone to the goal zone. Weight is seconds, using the cached walk lengths below |
| Lazy cache, filled the first time a zone needs it and kept: navmesh distance from each line arrival and each warp NPC in that zone to each exit line and each warp NPC. One mesh query per pair, not per bot | The walk inside the current zone, from the bot’s position to the first hop’s point. That query is the one `guardWalk` already does when the destination changes |

The whole multi-zone route is not laid onto the navmesh at once. Only the current hop is.

`neighborZones` (`bot_ai.cpp:1450-1477`) stays the camp preference list. The planner does not read it.

### Tick cost

| Work | Limit |
|---|---|
| Route search | Once per errand start, and once per failure retry in section 5. Not every 400 ms tick. A few hundred zone nodes is a memory search |
| Navmesh | The existing rule: when the hop’s point changes (`bot_move.cpp:425-426`). A fresh query also when `guardWalk` takes its one repath |
| How many bots may plan on one tick | 4 errands, or 2 ms, whichever comes first. The rest wait for a later tick. The walk they already have keeps stepping. ASSUMPTION: 4 and 2 ms are the proposed caps `bots.MOVE_PLANS_PER_TICK` (default 4) and `bots.MOVE_PLAN_MS` (default 2). The 400 ms think (`map_constants.h:44-50`) is the budget they have to fit inside, and that tick already does combat for every bot |
| Switches all off | `travel` reads one false flag and behaves as it does now. The graph is not built |

A hop cap, `bots.MOVE_HOP_MINUTES`, default 15, drops any route whose estimated seconds exceed it. The planner then tries the best warp edge if that stage is on. If that estimate also exceeds the cap, the errand fails as in section 5. The cap is what stops a low-level bot from starting a walk across a continent.

---

## 4. Staged plan

Six jobs. Each switch defaults false. Turning a later switch on does not turn an earlier one on. A caller moves off `travel` only under its own switch. Shared graph code is idle while every switch is off.

The mission and quest callers go first. The scripted errands that exist today are nation missions 1-1 through 1-3 (`goTo`, `walkZoneIn`) and the Prismatic Hourglass steps. Chocobo’s Wounds is the first new quest, and it waits for stage 6 because it exists to unlock a service edge. There is no general quest walker. A quest added later calls the same planner the mission runner uses.

Same-zone `travel` that exists only to fire `onZoneIn` stays a zone request in every stage. A walk inside the zone does not start that cutscene. That is `walkZoneIn` when the bot is already in the zone (`bot_mission.cpp:1223-1229`) and the hourglass unlock (`bot_hourglass.cpp:522-528`). Cross-zone, those two walk to a line and the zone-in itself fires the cutscene.

### Stage 1 — `bots.MOVE_MISSIONS` (default false)

Missions, and the hourglass cross-zone step.

| | |
|---|---|
| Files | New `bot_route.cpp` / `bot_route.h`. Hooks in `goTo` (`bot_mission.cpp:733-737`) and hourglass step (`bot_hourglass.cpp:536-542`). Settings in `settings/bots.lua.example` and a `settingOr` default false next to `missionsOn()` (`bots.h:186`) |
| Hooks | If the switch is on and the step’s zone differs, plan a line-only route and `guardWalk` the first hop. `walkZoneIn` from another zone uses that plan. `walkZoneIn` and hourglass unlock in the same zone keep their one `travel`. Warp, ship, and chocobo edges are absent |
| Test alone | `MISSIONS` on, this switch on, every later switch off. One key bot, Bastok or San d’Oria 1-1. The log shows a walk to a zone line and a destination equal to that line’s zone, and the 2-second finish in `JOB_MX_NOTES.md:29` is gone. A bot already in the cutscene zone still rezones once |
| Risks | Stuck on a wall if `guardWalk` gives up (section 5). A long 1-1 that crosses several zones can exceed 15 minutes and then fail the trip instead of finishing; that is the cap working. Low-level bots walk starter zones whose mobs aggro; death already homepoints (`bot_ai.cpp:6817-6834`). Several key bots on one line at once share the 8 spawn slots (`zone.cpp:331-348`); they cross as they arrive, not on the same tick. Tick cost is one plan per trip plus one mesh query per hop |

### Stage 2 — `bots.MOVE_TOUCH` (default false)

Needs at least one caller switch (stage 1 is the one to test). Registers crystals and guides the walk passes.

| | |
|---|---|
| Files | The detour lives in the route walker. No new `travel` call |
| Hooks | On a hop, if an unregistered Home Point or Survival Guide in this zone is within a 2-minute detour, walk there and talk. Stock Home Point `onTrigger` registers the bit. Era override: do not open a warp menu that is not there; skip the crystal unless open question 2 says to set the homepoint. Survival Guide first click registers and returns |
| Test alone | Stage 1 on, this on, stage 3 off. After a 1-1 that enters a city, `hasTeleport` for that crystal or guide is set, and the bot did not warp |
| Risks | A detour into a crowd of bots at one crystal. Cap of one registration per hop. The talk uses the mission event wait (`kEventWait` 30 s); a missed event skips the detour and continues the route. Tick cost is one extra short walk, not a new plan per tick |

### Stage 3 — `bots.MOVE_WARPS` (default false)

Paid shortcuts for whichever callers are already walking. Test it with stage 1.

| | |
|---|---|
| Files | Edge filter in `bot_route.cpp`. The Home Point and Survival Guide menus use the same event packets missions already send. Warp uses the cast packet those spells already take (`0x001A`) |
| Hooks | Home Point edge only when the era override is off and `HOMEPOINT_TELEPORT == 1`. Survival Guide edge. Warp and Warp II when `CanUseSpellWith` passes and MP is enough. Outposts, ships, and chocobos stay out |
| Test alone | A bot with the nation crystal bit and enough gil takes one warp when the walk estimate is longer. A bot with no gil still walks the lines. A server with the era module loaded never takes a Home Point edge |
| Risks | A warp chain can trip `zoneLoopBlocked` (5 destinations in 30 s). The planner counts a warp as a zone change and will not chain more than one warp per route. Gil is spent by the script, so a bug that double-fires the menu spends twice; the event runner’s one-option rule is the guard. A homepoint Warp that lands in the wrong nation is a legal player outcome and can make the rest of the route longer; the estimate has to include the walk from that homepoint |

### Stage 4 — `bots.MOVE_PARTY` (default false)

Party gathering and camps.

| | |
|---|---|
| Files | `follow` (`bot_ai.cpp:798-808`), recruit yank (`7682`), camp leader (`7762`), camp member split (`7772`), starter yank (`bot_module.cpp:1064`) |
| Hooks | Cross-zone follow plans a route to the leader’s zone and walks it. The leader is the goal zone, not a moving point: the plan is recomputed when the leader changes zone, and at most once per `MOVE_HOP_MINUTES` window so a leader who zones every tick cannot replan every tick. Camp head-out and the wipe return use the planner to `returnCamp`. The split-map member walks to a line whose destination the other process owns; `queueHandoff` still runs if that is how a line onto another process is delivered, and it runs from the line crossing, not from `travel` to the camp coordinates. Starter yank walks to the nation’s starter zone |
| Stays instant inside this stage | Sky, Sea, and Dynamis. `refuseEvent` stays. When `SKY` or `SEA` is on, follow into those zones still uses `travel` (`808`). Dynamis entry stays the stage 5 caller. The 50-yalm same-zone `WarpTo` (`812-820`) stays |
| Test alone | This switch on, `MOVE_MISSIONS` off. A party whose leader walks a zone line is followed on foot. Members do not appear on the leader the same tick. A mission bot still `travel`s. The zone-loop log line stays quiet for a normal head-out |
| Risks | A whole party on one path. Members follow the leader’s route offset by their own arrival at the line, which is the 8-slot spawn. A 10-minute `kReturnCap` (`bot_ai.cpp:121`) can fire before a 15-minute hop finishes; the return uses the smaller of the two and then idles, which is today’s cap. Low-level recruits walking to a high camp die and homepoint; section 5 then retries the walk once. Split-map handoff from a line the other process does not own leaves the bot in the last zone it reached; it does not `travel`. Tick cost: one plan per party when the leader changes zone, not one per member per tick. Members reuse the leader’s hop list |

### Stage 5 — `bots.MOVE_FREE` (default false)

Free-time activities.

| | |
|---|---|
| Callers | `seekPrey` `2170` and `2223`, `roamStarting` `3887` and `3934`, `goToSpot` `3567`, fishing `2416`, crafting `2877`, shop `886`, bazaar sit `1954`, bazaar replay `6772` (the replay walks; the hold still clears prices first), auction `1406`, Dynamis entry-zone `5120` |
| Stays instant inside this stage | `balance` (`bot_module.cpp:2274`) and `placeAt` (`2254`). Those fill a player’s zone. They are not an errand a player walks. Dynamis interior stays refused |
| Test alone | `ACTIVITIES` on, this switch on, party and mission switches off. One bot set to fish from a neighboring zone walks to the water. `balance` still places a bot into a player zone with `travel` / `placeAt` |
| Risks | Many idle-looking bots suddenly pathing when `ACTIVE_EVERYWHERE` is also on. The plan queue (4 per tick) is the cap. Auction’s 4 starts a minute can queue more walks than the plan budget; the extras wait, they do not `travel`. A bazaar bot that walks to Jeuno spends the sit clock on the road; if the hop cap fails the trip, it stays where it is and tries again next activity pick. Aggro on the road to a guild is the same death path as stage 1 |

### Stage 6 — `bots.MOVE_SERVICES` (default false)

Chocobo, ships, ferries, outposts. Test with one caller switch on (stage 1 or 5).

| | |
|---|---|
| Files | Service edges in `bot_route.cpp`. One quest runner for Chocobo’s Wounds, built on the mission event pattern, not a new movement primitive. Each dock’s `onTransportEvent` is read in that job before an edge is added. Ferry ticket prices were not cited here on purpose |
| Hooks | A route may rent a chocobo, wait on a dock, or pay an outpost the bot has already unlocked. The licence quest runs once when the bot is level ≥ 20 and a route wanted a chocobo. The airship pass is purchased only when open question 4 is answered yes and the bot has the gil |
| Test alone | A licensed bot in Southern San d’Oria rents and lands in West Ronfaure (`rental_chocobo.lua:41`). A bot with no pass stands off the San d’Oria airship boundary and does not enter zone 223. A bot without an outpost bit does not pay the teleporter |
| Risks | A dock wait holds a bot for up to one 864-second airship cycle (`port_san_doria/zone.yaml:37`). The hop cap drops that edge when the wait is too long, so a mission does not stand on a dock for 15 minutes unless the estimate fits. Mounted bots that path into a non-mount line are stopped by the same check as players (`0x05e_maprect.cpp:346-350`); the planner must not offer that line. Congestion at one renter: one rental event at a time per NPC, same as a player queue. Tick cost while waiting on a dock is a clock compare, not a mesh query |

### Stays on `travel`, or on the player packet, after all six

| What | Why it stays |
|---|---|
| `balance` `bot_module.cpp:2274` | Population fill for a real player’s zone |
| `placeAt` `bot_module.cpp:2254` | Login placement, not a caller of `travel`, and not a walk |
| Death `HomepointMenu` `bot_ai.cpp:6834` | Already the player packet (`0x01a_action.cpp:387-388`) |
| Same-zone follow `WarpTo` past 50 yalms `bot_ai.cpp:812-820` | Not a zone change |
| `follow` into Sky or Sea while that switch is on `bot_ai.cpp:808` | Left instant. `refuseEvent` still blocks it when the switch is off |
| `travel` into Dynamis | Already refused (`6290-6296`). The markings walk stays |
| `walkZoneIn` and hourglass unlock when already in the zone | The cutscene is `onZoneIn`. A walk will not start it |
| Any caller whose switch is off | The point of the switches |

---

## 5. Failure

A caller whose switch is on never uses `travel` as a quiet fallback. A caller whose switch is off keeps today’s `travel`.

| What happened | What the bot does |
|---|---|
| `guardWalk` gives up (15 s under 2 yalms, one repath, then the give-up log at `bot_move.cpp:535-559`) | One replan from the current position. If the next hop is the same point, fail the errand |
| The replan’s estimate exceeds `MOVE_HOP_MINUTES` (default 15), or no line path exists | If `MOVE_WARPS` is on and a warp edge fits under the cap and the bot can pay, take it. Otherwise fail the errand |
| Engaged or being attacked | Pause the hop. Do not replan every tick. Resume from the current position when combat ends. Missions already leave `think` to the fight when `onMission` returns false for a fighting bot (`JOB_MX_NOTES.md:11`) |
| Died | Today’s path: wait `kHomepointDelay` 60 s, or `kRaiseWait` 3 minutes when someone can raise (`bot_ai.cpp:119-120`, `6817`), send `HomepointMenu` (`6834`). That packet stays. After the homepoint, a mission trip resumes the step through the planner. A camp return resumes through the planner if `MOVE_PARTY` is on, and still stops at `kReturnCap` (10 minutes, `121`). A free-time activity ends, which is what death already does via `stopActivity` (`6792-6794`) |
| Zone loop hold (5 destinations in 30 s, hold 60 s, `715-762`) | The bot stands. The hold applies to line crossings and to any `travel` still in use. A real walk will not hit it. A warp plus a fast follow might. The hold is not a reason to `travel` |
| Errand failed | Missions: `stopTrip` “no path”, same words `goTo` uses (`bot_mission.cpp:750`). The next look is `MISSION_CHECK_SECONDS` later (default 30). Party follow: stand, and try again after 60 s, matching the zone-loop hold, not every tick. Party camp: stay in this zone and let the next camp check pick a camp here (`CAMP_MOVE_CHECK_SECONDS` default 60). Free time: drop the activity and pick again on its existing clock. Services: step off the dock or dismount and fail the errand the same way |
| Cannot see the leader because they are on another map | Walk to a line that enters a zone that process runs. If no such line fits the cap, stand. Do not `travel` to the leader’s coordinates |
| Zone line refuses (too far, zone closed, mounted into a non-mount zone) | Step back onto the mesh point in front of the line and try the cross once more next tick. A second refusal fails the hop and replans once |

`goTo`’s existing 30-second zoning timeout (`kEventWait`, `bot_mission.cpp:724-750`) still applies to the zone-change part of a hop. It does not apply to the walk. A walk is allowed to take the hop cap.

---

## 6. Open questions

1. Is `modules/era` loaded on the live server? If it is, Home Point teleport is not a route. Survival Guide NPCs may or may not be spawned. Stage 3 needs that answer before it prefers crystals.
2. Should a bot set its death homepoint to a nation crystal it touches, or leave the homepoint wherever character creation put it?
3. The 50-yalm same-zone `WarpTo` in `follow` (`bot_ai.cpp:812-820`) is still instant. Should a later job walk that gap too?
4. May a bot spend 500,000 gil on the airship pass (`Derrick.lua:21-26`), or do ship edges wait until a bot already holds the pass?
5. Is the hop cap 15 minutes, or should missions tolerate a longer walk so a 1-1 that crosses a nation never fails the cap?
6. The tick caps (4 plans, 2 ms) are sized for the example pool of 36 plus key bots. The job brief says ~500. Which population should the caps be tuned for?
7. Outpost warps need a supply run the bots do not do. Stage 6 uses only bits a bot already has. Should a supply run be a quest of its own, or should outposts stay out?
8. Ferry and manaclipper ticket rules were not cited. Stage 6 reads each dock script before adding the edge. Confirm that those rides are in scope at all.
