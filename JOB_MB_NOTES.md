# Job MB notes

Stage (b) only: with `MISSIONS` and `MISSION_RANK` on, a key bot (`endgameBot`) whose nation rank is 2 or higher reads `profile.rankpoints` and, while that total is under the next mission's bar and under 4000, gets crystals and trades them to the home conquest overseer. Stage (a) still owns a trip whenever a 1-1 through 1-3 step is waiting. Rank points are only read. The `0x036` trade is what changes them.

`MISSION_RANK` defaults to false (`settings/bots.lua.example:144`, `bots.h:190-193`). It is on only when `MISSIONS` is also on. `MISSION_RANK_FARM_MINUTES` defaults to 60 (`settings/bots.lua.example:145`, `bots.h:196-199`). `settings/bots.lua` was not edited.

This tree was not compiled. The game client was not launched.

## What changed

- `bots.h:606-608` marks a crystal trip and holds the hunt clock. `bots.h:710-713` remembers the last logged total, whether this bot is holding a donation, and whether this login has already asked for Signet.
- `bot_mission.cpp:1528-2229` is the rank runner, in the same file as stage (a). No new hook. `onMission` (`bot_mission.cpp:2234`) already runs from `bot_ai.cpp:7360`.
- When no 1-1 through 1-3 step is waiting, `onMission` (`bot_mission.cpp:2329-2335`) calls `onRankPoints`. A rank trip is dropped when a mission step is waiting (`bot_mission.cpp:2337-2339`), so the step owns the trip.
- A short key bot is not pushed a minute into the future just because it is fighting (`bot_mission.cpp:2316-2323`). The hunt clock counts those pulls. A walk to the guard waits for a tick that is not a fight, a bazaar, or the auction (`bot_mission.cpp:2225-2229`).
- The hunt does not set `farmItem`. Crystals are not in mob drop lists, so the farm index cannot find them. `onRankPoints` returns false and the existing camp and hunt code runs. The rank trip stays up so the empty-zone idle return (`bot_ai.cpp:7452`, which requires `!bot.mission`) does not park the bot.
- Inventory is spent before Signet, and Signet before the hunt. In a party the actor is the leader, otherwise the lowest character id. Everyone else returns false and keeps hunting or following. A resting bot is skipped so the next one can walk.

Logs, one line per change: `bots: <name> rank points <have>/<need>` (`bot_mission.cpp:1753`) and `bots: <name> traded <n> <crystal> to <guard>` (`bot_mission.cpp:1786`). A hunt that produces nothing logs `bots: <name> rank points stopped: <reason>` (`bot_mission.cpp:2017`) and goes back to normal play for an hour.

## Crystal facts

Worth is `scripts/globals/conquest.lua:729-747`. Fire through water (`4096-4101`) and the HQ inferno through torrent (`4238-4243`) are worth 12. Light, dark, aurora, and twilight (`4102-4103`, `4244-4245`) are worth 16. Clusters are not in that table and are not traded. Points per crystal are `floor(4000 / (rank * 12 - worth))` (`conquest.lua:1280`). At rank 2 that is 333 for a worth-12 crystal and 500 for a worth-16 crystal.

The bar is `getMissionRankPoints` (`scripts/globals/missions.lua:774-783`): `1024 * (crystals - 0.25) / (3 * rankPointMath(rank))` with `rankPointMath = 0.372*rank^2 - 1.62*rank + 6.2` (`missions.lua:748-750`). The Lua compare is `rankpoints >=` that float, so the runner stores the smallest integer that passes (`bot_mission.cpp:1612-1634`). The bars it will chase, skipping type-1 missions 4 and 11, are mission 3 (9 crystals), 5 (42), 10 (12), 12 (48), 13 (36), and 15 (44) (`bot_mission.cpp:1575-1576`). A lower-rank row is skipped once the bot's rank is already higher. Rank 1 returns 0 (`conquest.lua:1272-1273` refuses the donation).

2-1 at rank 2 (mission 3, 9 crystals) is 671.46, so the bar is 672. Mission 15 at rank 5 (44 crystals) is 2018.018, so the bar is 2019. The design table's 2018 is the nearest integer. 2018 does not pass the Lua compare.

`overseerOnTrade` (`conquest.lua:1252-1296`) accepts a crystal when `guardType <= FOREIGN` and the nation matches. `getItemQty` sums that item, so one `0x036` slot whose `ItemNumTbl` is the quantity is enough. The packet is rejected when the quantity is above the slot (`src/map/packets/c2s/0x036_item_transfer.cpp:122`). The quantity sent is the slot count clipped to the crystals still needed to reach the bar (`bot_mission.cpp:1681-1698`). A slot of 1 is sent as 1. A slot of 12 light crystals at rank 2, when the bar needs 2, is sent as 2. While the quantity is above 1 it is reduced so the trade stays under 4000. A trade is not started at 4000 (`conquest.lua:1275-1276`). A single crystal that would land on or past 4000 is still sent when the bot is under both the bar and 4000; the script caps at 4000 and turns the excess into conquest points (`conquest.lua:1285-1288`). Light, dark, aurora, and twilight are preferred, then the elementals, then the HQ elementals.

The home overseer is the conquest NPC in the same city as stage (a)'s home guard, not Ambrotien, Rashid, or Rakoh Buuma. Ambrotien's trade starts a mission cutscene and does not call `overseerOnTrade`.

| Nation | NPC | Zone | Id | Position | Event |
| --- | --- | --- | --- | --- | --- |
| San d'Oria | Aravoge, T.K. | 230 Southern San d'Oria | 17719397 | -104.935, 0, -53.120 | 32762 |
| Bastok | Crying Wind, I.M. | 234 Bastok Mines | 17735687 | -3.127, -1, -123.878 | 32761 |
| Windurst | Harara, W.W. | 241 Windurst Woods | 17764543 | 106.974, -5, -49.121 | 32759 |

Scripts: `scripts/zones/Southern_San_dOria/npcs/Aravoge_TK.lua:7-17`, `scripts/zones/Bastok_Mines/npcs/Crying_Wind_IM.lua:9-18`, `scripts/zones/Windurst_Woods/npcs/Harara_WW.lua:7-17`. Positions are the yaml `at` fields (`data/zones/southern_san_doria/npcs.yaml:1975-1978`, `data/zones/bastok_mines/npcs.yaml:121-124`, `data/zones/windurst_woods/npcs.yaml:3282-3285`). The trade does not open a cutscene. `send()` runs the handler before it returns (`overseerOnTrade` calls `addRankPoints` or `setRankPoints`), and the trade line is logged only when `profile.rankpoints` changed.

## Signet and drops

Crystals are added in `CMobEntity::DistributeRewards` (`src/map/entities/mob_entity.cpp:1215-1304`), item id `4095 + m_Element` (4096-4103). The mob must have an element, must not be `NoDrops`, must not be a battlefield, Dynamis, or Lumoria mob, must be harder than Too Weak, and must have an EXP bonus above -100 (`mob_entity.cpp:1186-1190`). The required effect is Sanction in West Aht Urhgan, Mamool Ja, Halvung, Arrapago, and Alzadaal (`1224-1229`); Sigil on the eight Front regions (`1233-1241`); Ionis in Adoulin and East Ulbuka (`1245-1247`); otherwise Signet when the region is below Tavnazian Archipelago and beastmen do not own it (`1251-1254`). Someone in the party, in the zone, within 100 yalms, has to carry that effect (`1269-1276`). Rates are 55% solo Signet, 45% party Signet, 30% Sanction, and 20% otherwise (`1285-1296`), rolled once per nearby player with the effect.

Camps in this module are classic field zones, which are Signet regions. Sanction, Sigil, and Ionis need a path this stage does not add. `bot_ai.cpp:6615-6618` already puts a silent Signet on every bot before `onMission`, so a drop can happen before the guard visit. The runner still talks to the home overseer once per login before it hunts, after it has spent crystals already in the bag. `overseerOnTrigger` starts `guardEvent` for a city guard (`conquest.lua:1414-1427`). `overseerOnEventFinish` option 1 calls `bestowSignet` (`conquest.lua:1588-1590`, `bestowSignet` at `29-34`), which deletes influence effects and adds a real-duration Signet. Garrison's finish only acts on cutscene `32753 + nation` with option 0 (`scripts/globals/garrison.lua:798-800`), and its trigger returns false (`garrison.lua:790-795`), so option 1 on the overseer event is the Signet grant.

A solo pool awards the crystal when the bag has room. In a party of bots the short bot lots one crystal per tick (`0x041`) when it can hold it, and passes it (`0x042`) when it cannot, so the pool does not sit on it. A real player in the party makes `onMission` return before any of that (`bot_mission.cpp:2260-2267`) and pauses the hunt clock. The 60-second NPC wait and the other-bot queue are the same ones stage (a) uses.

If the hunt reaches `MISSION_RANK_FARM_MINUTES`, the reason is the rule for the zone the bot is standing in (`bot_mission.cpp:1826-1868`): `bag full`, `no sanction`, `no sigil`, `no ionis`, `beastmen hold the region`, `no signet`, or `no crystal drop`. A bazaar or the auction pauses that clock. A guard failure uses the existing one-minute stop: `NPC not found`, `trade refused`, `event not started`, `no path`.

## Key off

`MISSION_RANK` false, or `MISSIONS` false: `onRankPoints` (`bot_mission.cpp:2131-2142`) drops a rank trip, and with no trip left waits a minute before looking again. An open Signet cutscene on a rank trip is finished with option `1<<30` (`bot_mission.cpp:55`, `988-992`) and the trip is dropped. `MISSIONS` false still does that for every trip (`bot_mission.cpp:978-986`). Rank 1, a met bar, and a full 4000 leave the bot on normal play and look again in a minute. A met bar logs the `<have>/<need>` line once.

## Not confirmed

- This tree was not compiled, and the client was not launched. `travel()` and a zone-in were not executed.
- The yaml `at` is what `goTo` walks to. A client DAT may name a different standing point. The talk and the trade use the NPC id from the same yaml row.
- An invisible character cannot trade. `0x036` returns before the NPC is offered the items, `rankpoints` stays put, and the line is `trade refused`.
- Whether a crystal lot wins against another bot in the same pool depends on the pool's existing roll. Solo award was read, not run.
- Pairs and the mission list menu are stage (a). This stage does not answer them.
