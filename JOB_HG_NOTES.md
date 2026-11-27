# Job HG notes

Key bots earn a Prismatic Hourglass in game. They do the quests themselves. Nothing in this change writes gil or a key item. `settings/bots.lua` was not edited. `dynaWaitxDay` and `BETWEEN_2DYNA_WAIT_TIME` were not touched. This tree was not compiled.

`src/bot_hourglass.cpp` is picked up by the module glob (`cmake/project/Modules.cmake` line 18, `GLOB_RECURSE` of `*.cpp` when the module has no `CMakeLists.txt`). The include path is the module root, so `#include "bots.h"` works from `src/`. `bot_module.cpp`, `bot_chat.cpp`, and the scheduler were not edited.

## What changed

`settings/bots.lua.example` lines 132–134, after `KEY_LINKSHELL`:

- `DYNA_HOURGLASS = false` — the errand. Needs `KEY_BOTS` and `DYNAMIS` as well.
- `DYNA_HOURGLASS_AT_ONCE = 2` — how many errands may run at once.
- `DYNA_HOURGLASS_COST = 50000` — gil for the hourglass when `main.PRISMATIC_HOURGLASS_COST` is missing or loaded as 0. The bot spends its own gil.

`bots.h`

- `hourglassOn` (lines 98–101): `keyBotsOn() && dynamisOn() && settingOr("bots.DYNA_HOURGLASS", false)`.
- `hourglassAtOnce` (lines 103–106): `settingOr` default 2.
- `hourglassCost` (lines 109–120): a non-zero `main.PRISMATIC_HOURGLASS_COST` already in `settingsMap`, otherwise `settingOr("bots.DYNA_HOURGLASS_COST", 50000)`. `settings::get` returns 0 for a missing key, so a missing server setting and an explicit 0 look the same. The server default in `settings/default/main.lua` line 223 is 50000.
- `HourglassPhase` / `HourglassTrip` (lines 501–524). Unlock is the Xarcabard zone-in. Vial is a city Trail Markings cutscene. Buy is the goblin trade.
- `Bot::hourglass`, `hourglassNext`, `hourglassSaveAt` (lines 588–590).
- `isEndgameBot` (lines 661–665): `keyBotsOn() && bot.keyBot`. The JP cohort belongs in this one helper when that job lands. Other bots do not run the errand.

`bot_ai.cpp` — four hooks, nothing else:

- `dynaMenu` (lines 4866–4872). The shrouded-sand refusal (DY notes item 6) now returns false only when `hourglassWantsVial` is false. `approachDynamis` still returns before `dynaMenu` when the bot has no hourglass (`bot_ai.cpp` line 4926), so a follow does not walk into this cutscene. The gate is here because the job asks for it.
- `think`, in the open-event block (lines 6516–6519): `hourglassFinish` before the gather finish and before `finishEvent`. `finishEvent` still sends `EndPara` 0 (line 282), which enters Dynamis on the Trail Markings menu. An hourglass trip never reaches that packet.
- `think` (lines 7117–7121), after the head-out block and before `joinOuting`: `onHourglass`. A real player in the party, or `company.player`, counts as busy.
- The empty-zone idle return (line 7210) also requires `!bot.hourglass`, so a fight that pauses the errand does not wipe the walk.

`src/bot_hourglass.cpp` is the errand. City rows (lines 64–69) are the four vial gates in `kDynaGates` (`bot_ai.cpp` lines 4823–4826). That table sits in an anonymous namespace, so the coordinates are copied, not linked. Goblin spots (lines 71–75) are the yaml rows below. The Xarcabard spot (line 77) is the Trail Markings position from `kDynaGates` (`bot_ai.cpp` line 4828). The bot travels there. It does not talk to that NPC.

## Event ids and options

Vial. `scripts/globals/dynamis.lua` `entryNpcOnTrigger` (lines 341–353) starts the cutscene only when main level is at least `main.DYNA_LEVEL_MIN` (default 65, `settings/default/main.lua` line 221), `Dynamis_Status` bit 0 is set, the zone has `csVial`, and the player has no vial. `entryNpcOnEventFinish` (lines 383–385) gives `VIAL_OF_SHROUDED_SAND` and clears bit 0. The option is not read. Any option, including cancel, grants the vial.

| Zone | csVial | File |
| --- | --- | --- |
| Southern San d'Oria | 686 | `dynamis.lua` line 32 |
| Bastok Mines | 203 | line 44 |
| Windurst Walls | 455 | line 56 |
| Ru'Lude Gardens | 10016 | line 68 |

The bot sends `EndPara` 0 (`src/bot_hourglass.cpp` line 678). That is the client's skip. Those four ids are the only city events treated as known (`vialEvent`, lines 176–190).

Bit 0 is not set by talking to the city markings. `scripts/zones/Xarcabard/Zone.lua` `onZoneIn` (lines 31–37) plays cutscene 13 when the player has no vial, nation rank is at least 6, main level is at least `DYNA_LEVEL_MIN`, and bit 0 is clear. `onEventFinish` (lines 73–74) sets bit 0. The option is not read. The bot sends `EndPara` 0 for event 13 only.

`csFirst` (Sandy 692, Bastok 209, Windurst 459, Ru'Lude 10020) enters Dynamis on every option, including cancel (`dynamis.lua` lines 392–408: the `or csid == info.csFirst` is not inside the option check). The bot talks only when bit 0 is set, it has no vial, and the zone's `csVial` is non-zero, which is the branch that starts `csVial` (lines 348–353). It does not talk into `csFirst` or `csMenu`.

Purchase. `hourglassAndCurrencyExchangeNPCOnTrade` (lines 935–942) starts the event when the player has the vial, the trade is exactly `main.PRISMATIC_HOURGLASS_COST` gil, the trade count is 1, and the player has no hourglass. `hourglassAndCurrencyExchangeNPCOnEventFinish` (lines 1055–1057) calls `tradeComplete()` and gives `PRISMATIC_HOURGLASS`. The option is not read.

| NPC | Zone | id | baseCs | event (baseCs + 4) |
| --- | --- | --- | --- | --- |
| Haggleblix | Beadeaux | 17379846 (`data/zones/beadeaux/npcs.yaml` line 745) | 130 (`dynamis.lua` line 846) | 134 |
| Lootblox | Davoi | 17388036 (`data/zones/davoi/npcs.yaml` line 803) | 130 (line 888) | 134 |
| Antiqix | Castle Oztroja | 17396217 (`data/zones/castle_oztroja/npcs.yaml` line 867) | 50 (line 867) | 54 |

Beadeaux and Davoi share event id 134. The zone tells them apart (`buyEvent`, `src/bot_hourglass.cpp` lines 193–205). The bot sends `EndPara` 0. The trade is packet 0x036 (`sendGil`, lines 385–397): `ItemNum` 1, inventory slot 0, quantity equal to `hourglassCost()`. That is the same packet shape gather uses (`bot_ai.cpp` lines 2548–2560). Slot 0 is gil (item 65535). The handler's `trade:getGil()` is the quantity offered, not the stack still in the bag, so a bot with more than the cost still pays exactly the cost.

Unknown events. `utils.EVENT_CANCELLED_OPTION` is `1 << 30` (`scripts/utils/utils.lua` line 8). `hourglassFinish` (lines 669–672) sends that and logs `bots: <name> hourglass errand stopped: cutscene options unknown`. Talk is 0x01A `Talk` (`sendTalk`, lines 375–380).

## How an errand runs

A bot is eligible when `hourglassOn()` is true, `isEndgameBot` is true, it is not a citizen, `GetMLevel()` is at least 75, it has no hourglass, and it is not busy: a real player in its party, Sky, Sea, or any classic Dynamis zone (switches ignored), in a fight (`IsEngaged` or a battle target), dead, not `Status::Normal`, in a mog house, or on a bazaar or auction trip. Eligibility is checked at most once a minute (`onHourglass` lines 739–743). An errand already running is ticked every think so it can walk.

At most `DYNA_HOURGLASS_AT_ONCE` bots hold a slot (`gErrand`). A logged-out bot is dropped when `zoneutils::GetChar` is null. Saving gil does not take a slot.

Without the vial, and with bit 0 clear, nation rank must be at least 6 (`profile.rank[nation]`, the same array `getRank(getNation())` reads). Rank below 6 logs once and waits 6 hours: `bots: <name> hourglass errand stopped: nation rank N (needs 6)`. Rank is not granted. Pool characters default to rank 1 (`sql/char_profile.sql` lines 16–18). Below `DYNA_LEVEL_MIN` (when that setting is non-zero) is the same 6-hour stop: `below DYNA_LEVEL_MIN`. A bot under level 75 simply waits; it does not log.

The vial itself is free. The bot `travel()`s to the Xarcabard markings, including when it is already in Xarcabard, because cutscene 13 only runs from `onZoneIn`. `enterZone` sends the login packet, which is the existing zone-in. It then finishes event 13 with option 0 and `travel()`s to the nearest city Trail Markings. Nearest matches the shop score (`bot_shop.cpp` `vendorScore`, lines 144–168): same zone by distance, otherwise 100000, plus 100000 when `zoneLocal` is false, minus 20000 for the home city (Sandy, Bastok Mines, or Windurst Walls). Ru'Lude has no nation bias. It walks to within 4 yalms, talks, and finishes the vial event with option 0.

With the vial and less gil than the cost, it logs at most once an hour `bots: <name> saving for hourglass (<have>/<cost>)` and keeps normal play (`onHourglass` lines 764–771). Gil is inventory slot 0. Nothing moves gil.

With the vial and enough gil, it `travel()`s to the cheapest goblin by that same score, without the nation bias. All three charge the same gil. A tie keeps table order: Haggleblix, then Lootblox, then Antiqix. It trades the cost and finishes the event with option 0. The log is `bots: <name> bought a prismatic hourglass` (line 686).

Before a zone change, and again before walking up to the NPC, it sends party leave (the existing `leaveParty`). `think` returns while the errand owns the tick, so `follow` does not drag the party along. The cap of 2 is why a whole Keystone party is not sent.

A real player within 6 yalms of the NPC (`ForEachChar` only while the bot is standing there) delays talk and trade for up to 60 seconds. The bot then drops the errand and tries again in a minute. That is not a failure log. A fight keeps the trip and returns to combat. Death returns from `think` before this hook, so a raise resumes the trip. A homepoint into some other zone asks `travel()` again. One stale zone request is retried; a second miss logs `no path` and waits 6 hours.

Other failures, each logged once as `bots: <name> hourglass errand stopped: <reason>` and then a 6-hour cooldown: `no path` (the zone request does not finish within 30 seconds), `NPC not found` (one `GetEntity` per zone visit, not a zone scan), `event not started` (no event within 30 seconds of the talk, the trade, or the Xarcabard arrival), `event did not grant the vial`, `event did not grant the hourglass`, `event did not set Dynamis_Status`. The NPC's live position replaces the table point after that one lookup, so the 6-yalm packet check is against the NPC.

Fishing and crafting are stopped with the existing helpers when an errand starts. A gather or shop trip is dropped. A bazaar or auction trip is left alone; the errand waits a minute instead of tearing one down.

## Key off

`hourglassOn()` is false when `DYNA_HOURGLASS`, `KEY_BOTS`, or `DYNAMIS` is off. `onHourglass` then drops any trip and returns false (lines 710–716). No new errand starts. `hourglassWantsVial` is false, so `dynaMenu` refuses the shrouded-sand cutscene the way it did before this job.

An event that is already open is still ended, on the tick `think` sees it, so the bot is not left in a cutscene. A known vial, purchase, or Xarcabard event is finished with option 0. Those scripts grant the item or set the bit on every option, so a cutscene that has already started still completes. Any other event gets the cancel option and the 6-hour log. The following tick, with the key still off, drops whatever trip remains.

## What could not be confirmed

This tree cannot be compiled here. The manager's build is the first compile.

Same-zone `travel()` is the path already used to change zones. `enterZone` (`bot_module.cpp` around line 2347) sends login, and the login handler runs `onZoneIn`. That was not executed here, so cutscene 13 on a bot already standing in Xarcabard is inferred from that path.

`send()` is synchronous, the same assumption shop and gather make. `giveKeyItem` and `tradeComplete` are assumed to have finished before `send()` returns. If they have not, the bot logs `event did not grant ...` and waits 6 hours.

A walk that never gets within 4 yalms is not on the 30-second timer. The 30 seconds cover the zone request and the event opening. `walkTo` keeps trying.

The trade packet returns without an event while the bot is invisible (`0x036_item_transfer.cpp` lines 58–62). That becomes `event not started` and a 6-hour cooldown.

Xarcabard `onZoneIn` plays cutscene 4 or 5 instead of 13 when `unbridledPassion` is 3 (`Zone.lua` lines 38–47). Those ids are unknown, so the bot sends cancel. `onEventFinish` still sets the var to 4 (lines 68–72). The errand stops for 6 hours. A later attempt can play cutscene 13.

A split-map handoff drops the in-memory trip, the same way a shop trip is dropped. The other process can start a new one. The slot is pruned once `GetChar` is null.

`csFirst`, if it ever opened, would enter Dynamis on the cancel option as well. The talk is gated so that branch is not the one the script starts. That was not exercised.

Bots' live nation rank on M1RV was not read. The SQL default is 1, and this change does not raise it.

There is no inter-zone distance. "Nearest" is the shop score above. Client movement while a cutscene is open was not re-checked; it is the same limit DY and the event finish already have.

## M1RV test plan

Turn on `DYNA_HOURGLASS`, `KEY_BOTS`, and `DYNAMIS`. Leave `DYNA_HOURGLASS_AT_ONCE` at 2 and `DYNA_HOURGLASS_COST` at 50000 unless `main.PRISMATIC_HOURGLASS_COST` is set to something else. Do the SQL while the character is logged out. A live bot will not see it until it loads again. Do not grant the hourglass or the vial from a GM command for (a). The bot has to come back with them itself.

Gil, 60000 for (a) and 3000 for (b):

```sql
UPDATE char_inventory
SET quantity = 60000
WHERE location = 0 AND slot = 0
  AND charid = (SELECT charid FROM chars WHERE charname = 'Name');
```

Nation rank 6, on the nation that character actually is (0 Sandy, 1 Bastok, 2 Windurst on `chars.nation`):

```sql
UPDATE char_profile
SET rank_sandoria = 6
WHERE charid = (SELECT charid FROM chars WHERE charname = 'Name');
```

Use `rank_bastok` or `rank_windurst` for the other nations. Rank 1 logs `bots: <name> hourglass errand stopped: nation rank 1 (needs 6)` and the bot does not travel for 6 hours.

(a) A level-75 key bot, rank 6, 60000 gil, no vial, no hourglass, not in a party with a real player. It zones to the Xarcabard markings, finishes cutscene 13, zones to its nation's city Trail Markings (or whichever city scores nearer), talks, and receives the vial. It then zones to one of the three goblins, trades 50000 gil, and logs `bots: <name> bought a prismatic hourglass`. Slot 0 gil is 10000 lower. Key items live in the `chars.keyitems` blob, so the practical checks are the log, the gil drop, and that the bot will now walk up to the Trail Markings for a Dynamis follow instead of waiting with no hourglass. A third key bot does not start an errand while two are already out.

(b) A level-75 key bot that already has the vial and has 3000 gil. Once a minute at most it may check, and at most once an hour it logs `bots: <name> saving for hourglass (3000/50000)`. It does not zone to a goblin and it keeps hunting or standing as it did before. Gil does not change. A bot with 3000 gil and no vial still does the vial first (that cutscene is free) and only then logs the saving line.

(c) While the bot is in range of the Trail Markings or the goblin, stand a real player within 6 yalms of that NPC. The bot does not talk or trade. It waits up to 60 seconds, then leaves and tries again about a minute later. There is no `hourglass errand stopped` line for that wait.

(d) Set `DYNA_HOURGLASS` false (or `KEY_BOTS` or `DYNAMIS` false) and reload settings. The same level-75 key bot with 60000 gil and rank 6 does not zone to Xarcabard for this, does not take the vial cutscene, and does not trade a goblin. A Dynamis follow still refuses the city shrouded-sand cutscene. No `saving for hourglass` and no `bought a prismatic hourglass` lines.
