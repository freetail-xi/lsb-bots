# Job SC notes

`CRAFT_SUPPLY` is off by default. While it is off, a failed craft still stores the missing item on `wantedItem` and logs `bots: <name> needs <item> (<id>) to craft`. No plan is stored, no extra log line is written, and the activity weights are unchanged.

While it is on, one failed craft works out one plan and keeps it for 30 minutes. The same item is not replanned or relogged until that plan ends. The plan lives on `Bot::supply`. `wantedItem` is set only for a farm plan or an auction plan, because that field is what the existing farm and auction paths already follow.

## What changed

`settings/bots.lua.example` line 49. `CRAFT_SUPPLY = false`. `settings/bots.lua` was not edited.

`bots.h`

- Lines 331-365. Source ids (`kSupplyNpc` 1 through `kSupplyNone` 6), `SupplySkip`, `Supply`, `SupplySpot`.
- Line 484. `Bot::supply`. Line 483. `wantedItem` is still the farm/auction target. A shop, craft, or gather plan leaves it at 0.
- Lines 615-616. `farmSupplyZone`, `gatherSupply`.
- Lines 647-648. `settleSupply`, `supplyCensus`.
- Line 695. `matListed`.

`bot_trade.cpp`

- Lines 1091-1135. `pickSynth` takes the bot. If the plan is an intermediate and the bot can make that recipe, that recipe is the next synth, for the main craft or the second craft.
- Lines 1172-1175 and 1241. A recipe on the give-up list is skipped in the guide walk and in the skill-band scan. `craftToBuy` (line 2551) is unchanged.
- Lines 1414-1741. The plan. `clearSupply`, `settleSupplyAt`, `noteSkip`, `takeSupply`, `logSupply`, `planSupply`.
- Lines 1743-1756. `rememberGap`. The switch off keeps the old log. The switch on calls `planSupply`.
- Lines 1760-1783. `settleSupply` and `supplyCensus`. The census waits 10 minutes, then logs every 10 minutes: `bots: craft supply: npc {}, craft {}, gather {}, farm {}, ah {}, none {}, done {}, gave up {}`.
- Lines 2682-2696. `startCrafting`, when the switch is on and nothing can be made, plans the missing item and returns. The next craft is immediate only when the plan is to craft an intermediate. Otherwise it is the usual 10 minute rest. The old guide-buy path below that is the switch-off path.
- Lines 2901-2923. A craft trip that runs out of materials plans the same way, and an intermediate plan is allowed to synth again immediately after `stopCrafting`.

`bot_ai.cpp`

- Line 7. Includes `bot_helm_data.h`.
- Lines 1980-1983. `stopActivity` settles the plan when the bot is still in the world.
- Lines 2808-2853. `helmByKind` and `liveHelm`. A planned gather names the point (`Mining Point` and the rest). That call does not apply `helmAllowed`, so a bot holding a sickle can still mine. The tool restock on the existing gather trip hands them the pickaxe. With no name, `liveHelm` is the old nearest point they already have a tool for.
- Line 3265. `noteCensus` calls `supplyCensus` next to `auctionCensus`.
- Lines 3351, 3376-3378, 3428-3438. `adjustedWeights` settles first. Farm still gains 24 from `wantedItem`, except an auction plan. Gather, craft, and auction each gain 24 for their own plan, and only when that weight was not already zeroed.
- Lines 3802-3811. Once the bot is in the planned zone, gather walks to that kind of point.
- Lines 3937-3977. `supplyHelmSpot` and `startGathering`. A gather plan uses the planned zone and kind. Anything else still uses `pickHelm`.
- Lines 4305-4394. `gatherSupply` and `farmSupplyZone`, outside the anonymous namespace so `bot_trade.cpp` can call them.

`bot_auction.cpp` lines 1206-1214. `matListed`. True only when `AH_ENABLED` and `AH_BUY` are on, `AH_BUY_MATS` is on, and `offerFor` would place a stack bid (sale history, budget, a free slot, and a real-player listing above `AH_PLAYER_RESERVE`).

`bot_helm_data.h`. 281 generated rows. `tools/build_helm_supply.py` rebuilds it. Do not edit the header by hand.

## Where each source reads

NPC. `shopSells` is the generated shop table (`bot_shops_data.h`, from shop Lua and npc yaml). The trip is `shopForSupplies`. It starts only when `SHOPPING` is on (default false, the same default as `shoppingOn`), the bot has gil, and an open vendor can sell the item at the bot's guild rank. A trip that cannot start is not a plan. The order falls through.

Intermediate. `synth_recipes` rows already loaded into `gRecipes`: `Desynth = 0` and an empty `content_tag` (`bot_trade.cpp` lines 1881-1886). The result is the missing item, the key item is held, and the main craft is the bot's main or second craft. The recipe cap must be at or under skill/10 + 10. There is no lower band, so a high-skill crafter can still make a cap-2 recipe. Every crystal and ingredient is already in inventory, or `SHOPPING` is on and `shopSells` it. A fully held recipe is preferred when the buy trip does not start. The log names the first short non-crystal ingredient.

Gather. `scripts/globals/hobbies/helm/data.lua` on the server, joined to `sql/item_basic.sql` names and `sql/zone_settings.sql` zone ids. The floor is the lowest aggressive-mob level in that zone, the same rule as `tools/build_craft_guides.py` (notorious, scripted, event, fished, pet, and ally templates skipped). Floor 0 does not skip. A zone is skipped when its floor is above the bot's level + 5. The generator also drops gated zones, names ending in `_S` or starting with `ABYSSEA`, and zone ids 256 and up. At runtime the zone must still be a loaded field zone in `helmSpots`, and `afterEra` is checked again. The closest by `zoneRank` wins. Kinds match `helm_type.lua`: 1 harvest sickle 1020, 2 excavate pickaxe 605, 3 logging hatchet 1021, 4 mining pickaxe 605.

Farm. The existing Z1b index (`farmIndex` / `canFarmItem`): loaded field zones, normal mobs, yaml drop lists. The level window is `soloGaps` (most jobs -3 to +1, BST/RDM/NIN/BLU/SMN -1 to +2). `farmSupplyZone` is only the zone name in the log. The walk is the existing `startFarm`, which follows `wantedItem`.

Auction. `matListed`, which is the bid `matOffer` would place. A row in the house is not enough on its own.

Give up. Source `none`. The recipe id is kept on a 4-slot skip list for 30 minutes. `pickSynth` will not choose it. Other recipes can still be chosen after the normal 10 minute craft rest.

A plan is done when the inventory count of that item (`held`, not `getItemCount`) is higher than it was when the plan was made. That is counted from `adjustedWeights` and from `stopActivity`. A `none` plan counts as given up when it is made, and not again when it expires. Any other plan counts as given up only if it expires unfinished. Replacing a plan that has not expired does not count as given up.

## Crystals

There is no bot activity that goes looking for a weather or a day. The server adds a crystal in `CMobEntity` (`src/map/entities/mob_entity.cpp` lines 1216-1304): if the mob's `m_Element` is set and someone in the party nearby has the region's effect (Signet in a Signet region), it pools item `4095 + m_Element`. Weather only decides which elemental mobs spawn (`spawn_handler.cpp` `onWeatherChange`). It does not pick the crystal.

Bots always wear Signet (`bot_ai.cpp` lines 5165-5168), so those drops happen on their own while they kill. A crystal is otherwise planned like any other item. Wind Crystal 4098 is not sold, not a HELM drop, not a synth result, and not on a mob yaml drop list, so `canFarmItem` is false. The plan is the auction house when a bid would be placed, and give up otherwise.

## The five materials

Assumed for the first line of each: the switch is on, the shop table is loaded, and the bot does not already hold the item. "Shop starts" means `SHOPPING` is on, the bot has gil, and `shopForSupplies` finds an open vendor it is allowed to use.

Chunk of Copper Ore (640). Shop starts: npc. Several shelves sell it at rank 0 (for example `bot_shops_data.h` lines 1144 and 2003). Shop does not start: gather, mining, at the closest loaded zone whose floor is 0 or at most level + 5. The table rows are `bot_helm_data.h` lines 40-45:

| Zone | Id | Floor | Safe from level |
| --- | --- | --- | --- |
| Oldton Movalpolos | 11 | 32 | 27 |
| Newton Movalpolos | 12 | 65 | 60 |
| Yughott Grotto | 142 | 8 | 3 |
| Palborough Mines | 143 | 3 | 0 |
| Zeruhn Mines | 172 | 0 | always, when the zone is loaded |
| Gusgen Mines | 196 | 15 | 10 |

It is not a synth result. If none of those mines is loaded, farm is next: starter-zone mobs do drop it (West Ronfaure, South Gustaberg, and others). Then the auction house, then give up.

Flask of Distilled Water (4509). Shop starts: npc. Rank 0, usually 12 gil (`bot_shops_data.h` line 52 and many others). Shop does not start: craft, only when the bot's craft is alchemy (or the second craft), recipe 60004 is in reach (cap 2), and the bot holds both a Lightning Crystal (4100) and a Tahrongi Cactus (950). The cactus is `NOAUCTION|NOSALE` and is not on a shop shelf, so it cannot be bought. The recipe is `sql/synth_recipes.sql` line 3651: alchemy 2, crystal 4100, ingredient 950, result 4509, no content tag. Otherwise farm, if a loaded mob in the solo window drops it (yaml, not the Nyzul sql list; Nyzul is instanced and is not a field zone). Then the auction house, then give up.

Piece of Arrowwood Lumber (705). Shop starts: npc. Rank 0, 20 gil (`bot_shops_data.h` lines 2042 and 2076). Shop does not start: craft, recipe 2, woodworking cap 2, crystal Wind Crystal 4098, ingredient Arrowwood Log 688 (`sql/synth_recipes.sql` line 110). The wind crystal is not sold, so this is eligible only when the bot already holds one, and holds the log or can buy it (`bot_shops_data.h` sells 688). Lumber is not a HELM drop and not a normal mob drop. The log is a logging drop (`bot_helm_data.h` lines 79-87), but the missing item is the lumber, so the bot is not sent to log it. Otherwise the auction house, then give up.

Chocobo Feather (840). Shop starts: npc. Rank 0, 8 gil (`bot_shops_data.h` line 292 and others). Not a HELM drop and not a synth result. Shop does not start: farm, if a loaded mob in the solo window drops `chocobo_feather`. The only yaml entries are very-rare drops in La Theine Plateau, Konschtat Highlands, and Tahrongi Canyon. Then the auction house, then give up.

Wind Crystal (4098). No shop shelf, no HELM row, no recipe, no yaml drop. Auction house if `matListed` is true. Otherwise `none (no source)` and that recipe is skipped for 30 minutes. Signet kills can still put one in the pool without a plan.

## Assumptions

- The HELM table is base `data.lua`. The era module can remove a few later items at server start (ginger, woad, and similar). None of those are the five materials.
- Five unresolved lua item names were left out of the table. None of them are the five materials.
- A zone that is not loaded is not chosen. Zeruhn's floor of 0 does not make it a choice while the zone is absent.
- `SHOPPING` defaults to false. With that default the four sold materials do not take the npc plan, and the fallbacks above are what a watch will see. That matches the existing shop trip, which also refuses to start while shopping is off.
- An auction plan means a bid would be placed, not merely that a listing row exists. It also needs sale history, room in the budget and the bag, and a player listing above the reserve.
- Plans stick for 30 minutes. Getting one into inventory completes it. A give-up list holds four recipe ids.
- Source counts are plans made. `done` and `gave up` are outcomes. A gather plan that later succeeds is in both `gather` and `done`. A `none` plan is in both `none` and `gave up` from the start.
- This tree was not compiled. Calls were checked against the headers in this module and the server: `const CItem*` stays inside the existing `offerFor`, `GetMLevel` is only read, `hasKeyItem` takes `xi::KeyItem`, and `zoneRank` / `HelmSpot::zone` use `xi::ZoneId`.

## M1RV test plan

1. Leave `CRAFT_SUPPLY` false for one craft cycle. The log stays `needs <item> (<id>) to craft`. There is no `for <recipe>:` line and no `craft supply:` census line. Weights and trips match a build without this change.
2. Turn `CRAFT_SUPPLY` on and leave `SHOPPING` off. Fail a synth that is short copper. Expect one line, `gather (Zeruhn Mines)` or the closest loaded safe mine, then a gather trip to a Mining Point with a pickaxe even if the bot is holding a sickle. No second line for 30 minutes unless the ore arrives.
3. With `SHOPPING` on, gil on the bot, and a rank-0 ore vendor open, the same failure should log `npc` and take the existing shop trip instead of the mine.
4. Short lumber with no wind crystal held: not `craft`. Short lumber while holding a wind crystal and an arrowwood log, on a woodworking bot: `craft (arrowwood log)`, and the next synth is recipe 2 rather than the recipe that needed the lumber.
5. Short distilled water on an alchemy bot that is not holding a tahrongi cactus: not `craft`. With the cactus and a lightning crystal held: `craft`.
6. Short a chocobo feather with shopping off, standing near a loaded goblin in the solo window in La Theine, Konschtat, or Tahrongi: `farm` and a farm trip. Short a wind crystal with `AH_BUY` and `AH_BUY_MATS` off: `none (no source)`, and that recipe is not chosen again for 30 minutes. Another recipe can still be crafted after the 10 minute rest.
7. Put the planned item in inventory. The next activity roll, or the end of the current trip, counts it as done. Leave a gather plan untouched for 30 minutes and it counts as gave up. A `none` plan does not count a second time at expiry.
8. After 10 minutes, one census line. The first call after the switch flips on produces nothing.
