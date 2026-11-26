# Job SH notes

Free bots that are short a rod, bait, or a vendor ingredient walk to that NPC and buy it with the normal shop packets. When the bag has fewer than 5 free slots they walk to a vendor and sell loot. Gil and items change only inside those handlers.

## What the server does

A bot already acts by building a client packet (`bots::makePacket`) and handing it to `bots::send`, which calls `PacketSystem::dispatch`. Fishing and synth in `bot_trade.cpp` use that path. Shopping uses it too. `m_LastPacketType` is set only after a packet validates, so the sell confirm (0x085) has to be dispatched in the same tick as the appraise (0x084), and after it.

Regular shop:

- Talk is client packet 0x01A (`GP_CLI_COMMAND_ACTION`, action Talk). `src/map/packets/c2s/0x01a_action.cpp` accepts it within 6 yalms of a spawned normal NPC. The Lua `onTrigger` then runs.
- `scripts/globals/shop.lua`: `xi.shop.general`, `xi.shop.nation`, and `xi.shop.generalGuild` call `player:createShop`, `addShopItem`, and `sendMenu`. `createShop` / `addShopItem` in `src/map/lua/lua_base_entity.cpp` fill `PChar->Container`. The price is stored in the container quantity.
- Buy is 0x083 (`src/map/packets/c2s/0x083_shop_buy.cpp`). `ShopItemIndex` picks the container slot, `PropertyItemIndex` must be 0, and the packet is refused while the character is in an event. Quantity is clamped to the stack. The handler takes gil, then gives the item.
- Buy and sell do not measure distance again. The talk is the distance check.

Sell:

- 0x084 (`0x084_shop_sell_req.cpp`) appraises one inventory stack when the item has no `NoSale` flag, and stores it in the last shop-container slot. The price is `xi.shop.onSellPriceCheck` (fame-adjusted).
- 0x085 (`0x085_shop_sell_set.cpp`) completes the sale only when `SellFlag` is 1 and the previous packet was 0x084.

Guild:

- `scripts/globals/guild_shops.lua` plus `scripts/data/guild_shops.lua`. `player:openGuildShop` records `PChar->guildShopNpc_` and returns whether the counter is open (not the holiday, and the Vana'diel hour is in `[open, close)`).
- Buy is 0x0AA (`0x0aa_guild_buy.cpp`). It does not need a prior buylist. It calls `xi.guildShops.onPlayerBuy`. A quantity above the stack is rejected outright. A closed counter, an item that is not offered, or too little gil returns without changing gil.
- The day's offered flag is fixed when the counter opens, from stock greater than 0. Rows with initial stock 0 and restock rate 0 are never offered.
- `buyMax` in the script is the empty-shelf price. The gil actually taken is lower. The catalog uses `buyMax` so the budget check is conservative.
- Guild sell (0x0AC) only buys items that guild stocks. Loot is sold at an ordinary shop instead.
- Hours use `vanadiel_time::now`, `get_hour`, and `get_weekday` (`src/common/vana_time.h`). Weekday 0 is Firesday through 7 Darksday (`scripts/enum/day.lua`). Holiday 255 means none.

`xi.shop.generalGuild` ("24/8") uses the ordinary shop packet, not the guild packet. A row can require a craft rank (`GuildRestriction`). Rank is `PChar->RealSkills.rank[skill]` (`skills_t::rank[64]` in `src/common/mmo.h`). Skill ids are `data/enums/skill_type.yaml` (fishing 48, woodworking 49 through cooking 56). Bots start at craft rank 0, so only amateur (rank 0) general-guild rows are bought.

Nation shops (`xi.shop.nation`) stock a row only for some conquest places. Place 3 is always stocked. The catalog keeps place 3, and rows with no place number. After the talk, the container is what the buy packet uses. A row that did not make it in is skipped.

Stock is not in SQL. NPC positions are not in SQL either (`npc_list` is gone). They are `data/zones/<snake>/npcs.yaml` (`script` plus `at: [x, y, z, rot]`). Zone ids are the names in `sql/zone_settings.sql`. The folder key is the zone name with everything but letters and digits removed, lowercased (`Southern_San_dOria` and `southern_san_doria` both become `southernsandoria`).

Calling Lua at startup cannot see the stock tables that are local to each NPC script. The robust simple approach is the same as camps: `tools/build_shops.py` reads the Lua, the yaml, and the enums, and writes `bot_shops_data.h`. The module indexes that table once in `loadShopData`.

```
python -I tools/build_shops.py <freetail-server>
```

The generated header has 213 vendors and 2473 offers. Do not edit it by hand. The generator prints `Vendor{{` so the file on disk contains `Vendor{`.

Checked rows: Lusiane in Southern San d'Oria (zone 230) sells the willow fishing rod (17391). Lugworm (17395) is on nation and fishing-guild lists. Arrowwood lumber (705) is on the woodworking pattern shops at a catalog price of 20, including Beugungel's guild counter. Cauzeriste's general woodworking shop includes arrowwood log (688) at rank 0, skill 49. Fire crystal (4096) through dark crystal (4103) appear in no ordinary vendor list. Their `BaseSell` in `sql/item_basic.sql` is 15 to 80, and they are not `NoSale`. They stay on the farm path (`wantedItem`).

Gil: inventory slot 0, item 65535. `sql/char_inventory.sql` defaults `quantity` to 0. `sql/triggers.sql` `char_insert` (line 96) inserts that row with the defaults. `bot_pool.cpp` lines 150-151 delete `char_inventory` and insert one row again, still with quantity 0. Pool bots start with 0 gil. Nothing in this change writes a starting amount.

Spendable gil is `min(gil * SHOP_GIL_SHARE / 100, gil - SHOP_GIL_RESERVE)`, and 0 when gil is at or under the reserve. With the defaults, 0 gil or 1000 gil cannot buy. About 5000 gil leaves a budget of 1500 (30 percent of 5000, and 5000 minus the 1000 reserve), which covers a willow rod (about 72), 12 to 24 lugworms (about 9 each), and a few arrowwood lumber (20) while staying above the reserve. That amount is a suggestion for the test. The pool insert was not changed.

## Changes

`tools/build_shops.py` (new), `bot_shops_data.h` (generated, 213 vendors, 2473 offers).

`bots.h`

- 262-291: `ShopBuy` and `ShopTrip` (one NPC, up to 9 buy lines, or a sell scan).
- 372-374: `Bot::shop`, `shopGilNoted`, `shopNoSell`.
- 533-543: rod/bait/material queries and the shop entry points.

`bot_shop.cpp` (new)

- 68, 81-82: `SHOPPING` defaults true, share 30, reserve 1000, all through `settingOr`.
- 237, 366, 455, 474, 510, 700, 705, 746, 860: the log lines (buy, sell, no gil once, closed, no vendor, goes shopping).
- 281-294: keep-list. Echo drops, silent oil, prism powder, automaton oil (18731), shihei, rods, bait, fish, this bot's own craft materials, `wantedItem`, `farmItem`, anything equipped, all equipment, weapons, and linkshells, and Rare / Exclusive / NoSale / Linkshell.
- 553: `loadShopData` builds the item-to-vendor index once.
- 568: `shopForSupplies` picks the open vendor that covers the most wanted rows, then the nearest (same zone, then a zone this process runs, with a bias toward the bot's nation cities), then the cheaper list. One NPC per trip.
- 750: `shopForFishing` buys one usable rod and 12-24 bait (`GetRandomNumber(12, 25)`) when the bag does not already hold them.
- 789: `onShopTrip` walks with `travel` / `walkTo`, talks, ends an event with option 0, then buys or sells one stack per tick. A buy is logged only when slot-0 gil actually drops.
- 895: `shopSellIfNeeded` starts a sell at the nearest ordinary (non-guild) vendor when fewer than 5 slots are free.
- 943: `shopHoldsLoot` is true on the tick the bag first fills, before a trip exists, so the purge does not delete the loot before `think` can sell it.

`bot_trade.cpp`

- 188, 1144, 1265-1278: craft-material sets, filled for each recipe's main craft.
- 520: `busy` treats a shop trip like fishing or crafting.
- 1292-1314: `knownFishingRod`, `knownFishingBait`, `ownsCraftMaterial`.
- 1359-1362: a fishing trip with no usable rod or bait starts a shop trip and returns without the old "no usable rod or bait" line and without `nextFish`. If the shop cannot start, that old line and the 10 minute rest still happen.
- 1525: `craftToBuy` asks for four synths of the cheapest in-band recipe the bot cannot already make (main craft wins a tie, then the higher cap).
- 1679-1688: that list starts a shop trip. An item nobody sells is `rememberGap` (`wantedItem`). If the shop does not start, the old "needs ..." path and `nextCraft` still run.

`bot_ai.cpp`

- 100, 3162: the "nothing sells" comments now say a shop sell can take the loot. Farm and gather weights are still zeroed while the bag is nearly full.
- 3796-3799: once a fish or craft attempt has set a shop trip, the activity roller stops, so the same tick does not start Solo.
- 5190-5207: a free bot (no party, not a citizen) runs the shop trip before `runActivity`. This is after `followOrder` (line 4991), so an order still wins the tick. When the trip ends, the same tick can pick fishing or crafting.
- 5255-5266: the hunt path (ACTIVITIES off) also stops once a shop trip has started.

`bot_gear.cpp`

- 1168-1172: the bag purge also requires `!shopHoldsLoot`. Party bots and a sell that could not free the bag still purge.

`bot_module.cpp`

- 560: `loadShopData()` next to `loadTradeData()`.

`settings/bots.lua.example`

- 47-50: `SHOPPING = true`, `SHOP_GIL_SHARE = 30`, `SHOP_GIL_RESERVE = 1000`.

Party behaviour, camps, job changes, and chat are unchanged. Lookups run when a trip is chosen, then the trip keeps the vendor index. The NPC targid is cached after the first scan of the zone.

## Test plan (M1RV)

Settings: `SHOPPING` true, `ACTIVITIES` true. Startup should log `bots: shops: 213 vendors, 2473 offers`.

Pool bots have 0 gil, so a buy logs once `bots: <name> skips shopping: no gil` and then the old failure (`has no usable rod or bait`, or `needs <item> to craft`). To let a buy happen, set gil while that character is logged out (a live bot will not see a SQL write until it loads again):

```sql
UPDATE char_inventory
SET quantity = 5000
WHERE location = 0 AND slot = 0
  AND charid = (SELECT charid FROM chars WHERE charname = 'Name');
```

5000 is the suggested starting amount. It was not written into `bot_pool` or character creation.

Before and after, on `chars` / `char_inventory`:

```sql
SELECT c.charid, c.charname, i.location, i.slot, i.itemId, i.quantity
FROM chars c
JOIN char_inventory i ON i.charid = c.charid
WHERE c.charname = 'Name' AND i.location = 0
ORDER BY i.slot;
```

Slot 0 is gil (item 65535). A real purchase is a lower quantity there and a new stack of the item. A real sale is a higher quantity there and that stack gone.

Force a buy: take the rod and bait out of that character's inventory (or use a bot that never had them), leave gil at 5000, and let the free-bot roller pick fishing. Or turn `ACTIVITIES` off, set `FISH_CHANCE` high, and stand a real player in the bot's zone so the hunt look runs. Expect:

- `bots: <name> goes shopping at <npc> in <zone>`
- `bots: <name> buys 1 <rod> from <npc> at <zone> for <gil>g`
- `bots: <name> buys <12-24> <bait> from <npc> at <zone> for <gil>g`

A rod and bait sold by different NPCs are two trips. The second starts the next time fishing is picked.

Force a craft buy: a bot whose main craft is woodworking (RNG), with no arrowwood lumber. Expect a buy of lumber from a woodworking vendor. Crystals have no vendor, so the same attempt also logs `bots: <name> needs <crystal> (<id>) to craft` and that item stays the farm target.

Force a skip:

- No gil (quantity 0 on slot 0): one `skips shopping: no gil`, then today's failure line. Later gil still allows a buy.
- A guild that is shut (holiday, or outside its hours): `skips shopping: <npc> is closed`.
- An item with no row in the catalog: `skips shopping: no vendor for <item>`.

Force a sell: fill the inventory until fewer than 5 slots are free with something that is not equipment, not a crystal or lumber for that bot's craft, and not rare or Ex (a stack of a common drop). Expect `goes shopping`, then one `bots: <name> sells <n> items to <npc> for <gil>g` when the bag has 5 free slots again. Gil on slot 0 goes up by that amount. If nothing in the bag can be sold, the line is `skips shopping: nothing to sell` and the old purge may then delete the rest.

A bot in a party does not shop. Its bag still purges under 5 free slots, as before.

## Assumptions

- Crystals (4096-4103) are not on any ordinary vendor in this tree. They stay on Z1's farm path. Inferno, cyclone, and terra crystals show up in the celebratory chest, which was not catalogued.
- Nation shops contribute only place 3 (always stocked). Place 1 and 2 depend on conquest rank and were left out. After the talk, a missing container row is skipped.
- Regional shops, curio moogles, Valeriano, outposts, and celebratory chests were not catalogued. They are gated on conquest, key items, or an event option.
- Some NPCs open the shop from `onEventFinish` with a non-zero option. The bot ends the event with option 0, the same as the existing event skip. If the container stays empty, the trip logs that the NPC did not open and stops.
- Guild catalog prices are `buyMax`. The gil log is the amount the handler actually took, which can be lower.
- The NPC's internal name matches the script filename stored in the header (`Lusiane`, `Shih_Tayuun`). If a talk finds no NPC, the trip logs `no vendor` once the bot is standing on the catalog spot.
- A split map prefers a vendor in a zone this process runs. A handoff to another map process drops the in-memory trip, the same way a fishing trip is dropped.
- One vendor per trip, one buy or one sell per tick. Wants that vendor does not stock are bought on a later trip.
- A sell stops once 5 slots are free, or when nothing left is sellable. All equipment and weapons are kept, not only the pieces currently worn. Party bots are still purged.
- General-guild rows above amateur rank are not bought. Bots start at craft rank 0.
- Pool bots start at 0 gil. A starting amount of about 5000 is enough to shop under the default 30 percent share and 1000 reserve. That amount was not applied.
