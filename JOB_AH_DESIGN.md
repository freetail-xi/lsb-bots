# Job AH: bots and the auction house

Design only. No code in this module or in `freetail-server` was changed. Line numbers are from the tree read on 2026-11-26.

The bots are the economy: a few hundred of them, a handful of real players. They should list what they fish, craft, gather, and farm, and later buy gear, materials, food, and ammo, so a real player opening the auction house finds stock and a buyer. Prices stay near a real sale history. Listings stay few enough that the house does not become a wall of bot goods.

## 1. How this auction house works

There is one worldwide house. Listings have no zone column. Every sale packet stamps market 4, Jeuno (`src/map/packets/s2c/0x04c_auc.cpp:30`). A listing made in Bastok Markets is the same row a player sees in Jeuno.

### Tables

`auction_house` (`sql/auction_house.sql:13-29`) is both the live book and the price history. There is no separate history or price table.

| Column | Meaning |
| --- | --- |
| `id` | Listing id. |
| `itemid` | Item. |
| `stack` | 1 when the listing is a full stack, 0 when it is one item. |
| `seller`, `seller_name` | Who listed it. |
| `date` | When it was listed (unix time). |
| `price` | The seller's floor. A bid below this does not match. |
| `buyer`, `buyer_name` | Set when it sells. `buyer_name IS NULL` means still for sale. |
| `sale` | 0 while listed. After a sale, the gil the buyer actually paid. |
| `sell_date` | When it sold. |

`auction_house_items` (`sql/auction_house_items.sql:6-8`) is only the set of item ids that have ever been inserted. The insert trigger adds the id and ignores duplicates (`sql/triggers.sql:15-20`). With `search.OMIT_NO_HISTORY` false (the default, `settings/default/search.lua:15`), browse results do not use this table. Turning that setting on hides items that have never been listed (`src/search/data_loader.cpp:141-156`).

Deleting a character deletes that character's auction rows and delivery-box rows (`sql/triggers.sql:82-83`). The items and unpaid gil are gone. They are not returned.

### What a player can see

Browsing and price history go through the search server, not map packet 0x04E.

- Category browse is TCP type `0x15` (`TCP_AH_REQUEST`, `src/search/search_handler.h:47`). The handler reads a category id and optional job, race, and sort keys (`src/search/search_handler.cpp:518-537`). The rows are items in that `item_basic.aH` category, with a count of single listings and a count of stack listings. No asking price (`src/search/data_loader.cpp:159-212`, `src/search/packets/auction_list.cpp:49-53`). An item whose `aH` is 0 is category `NONE` and does not appear (`sql/item_basic.sql:36`). When `stackSize` is 1 the stack count is sent as -1 (`src/search/data_loader.cpp:215-218`).
- "Request more" (`0x10`) returns an empty page. The first request already sent every page (`src/search/search_handler.cpp:285-291`).
- Sale history is TCP `0x05` (single) or `0x06` (stack). Both call the same function. The stack bit in the packet, not the type alone, chooses the query (`src/search/search_handler.cpp:293-296` and `:565-571`). The query is the last 10 completed sales of that item and stack flag, newest first, then reversed for the packet (`src/search/data_loader.cpp:87-109`). The price in that packet is `sale`, the gil that was paid, and the names are seller and buyer (`src/search/packets/auction_history.cpp:45-53`).

The open asking price is not in either packet. A player prices from those ten sales and types a bid. The server then buys the cheapest listing whose floor is at or under that bid.

### Packets on the map

Client packet is `0x04E` (`GP_CLI_COMMAND_AUC`). Server reply is `0x04C`. Commands (`src/map/packets/c2s/0x04e_auc.h:101-110`):

| Command | Value | Role |
| --- | --- | --- |
| Open | `0x02` | Server only. The menu packet. |
| AskCommit | `0x04` | Seller names an item and a price. Server answers with the fee. Does not list yet. |
| Info | `0x05` | Open Sales Status. Reloads this character's open listings into memory. |
| WorkCheck | `0x0A` | Also sent on open. Sends those listings to the client. Info falls through into it. |
| LotIn | `0x0B` | Confirm the listing. Takes the item, takes the fee, inserts the row. |
| LotCancel | `0x0C` | Cancel one Sales Status slot. Returns the item. |
| LotCheck | `0x0D` | Re-read one Sales Status slot. |
| Bid | `0x0E` | Buy. |

`ItemStacks` is 0 for a stack and 1 for a single, on both the list and the bid (`src/map/utils/auctionutils.cpp:161-173` and `:285`, validator at `src/map/packets/c2s/0x04e_auc.cpp:46` and `:64`). Price must be from 1 to 999999999.

`AucWorkIndex` on LotIn, Bid, LotCancel, and LotCheck must be 0 through 6 or the packet is rejected (`src/map/packets/c2s/0x04e_auc.cpp:62` and `:69` and `:78`). For a listing, the inventory slot is `Param.LotIn.ItemWorkIndex`, and `ProofOfPurchase` does not read `AucWorkIndex`. For a bid, the item is `Param.Bid.ItemNo`. Any `AucWorkIndex` in 0..6 satisfies the validator. WorkCheck requires `AucWorkIndex` of -1 (`src/map/packets/c2s/0x04e_auc.cpp:56`).

The validator also rejects the packet in a zone without the auction-house misc flag, in jail, during an event, or with a non-zero result field (`src/map/packets/c2s/0x04e_auc.cpp:32-38`). It does not check distance to a counter, and it does not require the menu to be open.

### Listing

`SellingItems` (AskCommit) checks the inventory slot, that the item is not busy, that it lacks `ItemFlag::NoAuction` (`0x00000040`, `data/enums/item_flag.yaml:21`), and that a charged item still has all its charges. It then sends the fee back. It does not take the item (`src/map/utils/auctionutils.cpp:67-82`).

`ProofOfPurchase` (LotIn) does the work (`src/map/utils/auctionutils.cpp:134-237`):

1. A stack listing (`ItemStacks == 0`) is refused unless the slot's quantity equals `stackSize`. A single listing takes one from the slot and leaves the rest.
2. Fee, then clamped to `AH_MAX_FEE`:
   - Single: `AH_BASE_FEE_SINGLE + price * AH_TAX_RATE_SINGLE / 100`
   - Stack: `AH_BASE_FEE_STACKS + price * AH_TAX_RATE_STACKS / 100`
3. The fee is paid from inventory gil. Short gil fails the listing.
4. Open listings for this character (`sale = 0`) are counted. If `AH_LIST_LIMIT` is non-zero and the count is already at the limit, the listing fails. The fee was staged inside an `ItemClaimTransaction`, and that object rolls back on destruction if `commit` is not called (`src/map/items/transactions/item_claim.cpp:36-38`). A rejected listing does not keep the fee.
5. The item is removed and the row is inserted: `stack` is 1 when `ItemStacks` was 0 (`src/map/utils/auctionutils.cpp:215-220`).
6. Success reply is result 1. Failure reply used here is 197. Records of Eminence event `ROE_AUCTION_LISTING` fires.

Defaults (`settings/default/map.lua:51-60`): single fee 1 gil plus 1%, stack fee 4 gil plus 0.5%, fee cap 10,000, listing cap 7 per character. Cap 0 means no limit. The sales-status query itself is `LIMIT 7` (`src/map/utils/auctionutils.cpp:98`), so a cap above 7 needs the pagination module before the client can see the extra rows.

Opening sales status is refused for 5 seconds after the last open, with message 246 (`src/map/utils/auctionutils.cpp:91-116`). Listing and buying do not use that timer.

Cancel reads the in-memory slot filled by sales status, deletes one matching open row, and puts the item back in inventory (`src/map/utils/auctionutils.cpp:349-416`). The fee is not returned. Cancel fails when the inventory is full, or when the item is Rare and the character already holds one. The client only has slots 0..6, so a bot that never opens sales status cannot cancel.

### Buying

`PurchasingItems` (`src/map/utils/auctionutils.cpp:240-346`):

- No free inventory slot: fail `0xE5`. A Rare the character already holds, in any container: fail `0xE5`.
- Inventory gil (slot 0) under the bid: fail `0xC5`.
- Otherwise one row is updated: same item, same stack flag, `buyer_name IS NULL`, `price <= bid`, cheapest price, then oldest id, `LIMIT 1` (`src/map/utils/auctionutils.cpp:293-301`). No such row: fail `0xC5`.
- The buyer pays the bid, not the seller's floor. The row's `sale` column is set to the bid. Success reply is `0x01`, plus an inventory refresh.

So a bid of 5,000 against a floor of 1,000 pays 5,000, and the history records 5,000. The floor only decides whether the listing is eligible. A bot that bids above the going sale writes that higher number into the history the next buyer will see.

### Where the gil goes

The `auction_house_buy` trigger runs when a row with a seller is updated to a non-zero `sale` (`sql/triggers.sql:5-12`). It inserts one incoming delivery-box row:

- `itemid` 65535, which is gil (`src/map/items.h:166`).
- `quantity` is `sale`, the bid.
- `itemsubid` is the item that sold, so the client can name it.
- `extra` is the count (stack size, or 1).
- Sender is `AH-Jeuno`.
- `box` is 1 (incoming).

A second trigger assigns the slot. Incoming rows start at slot 8 and count upward (`sql/triggers.sql:23-32`). Slots under 8 are the eight cells the client is looking at. Slots 8 and up are the queue.

The seller does not have to be online. The gil waits until someone opens that character's delivery box.

### Collecting the delivery box

Map packet `0x04D` (`GP_CLI_COMMAND_PBX`). A normal player may use it in a residential area, or in a zone with the auction-house flag, or in a zone with the mog-menu flag (`src/map/packets/c2s/0x04d_pbx.cpp:137-140`). An auction-house city is enough. The seller does not need a mog house.

The sequence that turns a sale into inventory gil:

1. `PostOpen` (`0x0E`) sets the receive-box container (`src/map/utils/dboxutils.cpp:852-858`).
2. `Recv` (`0x06`) moves the oldest queued row (slot >= 8) into a cell 0..7 (`src/map/utils/dboxutils.cpp:423-508`). One row per call. Gil in cell 0 is given an extra delayed packet so the client prints it.
3. `Get` (`0x0A`) deletes that cell and gives the item (`src/map/utils/dboxutils.cpp:671-756`). Gil is currency, so a full inventory does not block it (`src/map/utils/dboxutils.cpp:687-690`).
4. `PostClose` (`0x0F`) clears the container.

`Check` (`0x05`) reports how many new rows are waiting. It is optional if the bot just keeps calling `Recv` until it fails.

Player-to-player mail is capped at `DELIVERY_BOX_MAX_INFLIGHT` 128 queued slots (`settings/default/map.lua:289`, counted in `src/map/utils/dboxutils.cpp:46-51`). The auction trigger does not consult that cap. A seller who never collects still grows the queue. Each `Recv` pulls one.

### Expiry

`search.EXPIRE_AUCTIONS` is true, `EXPIRE_DAYS` is 3, and the search server runs the sweep on `EXPIRE_INTERVAL` of 3600 seconds (`settings/default/search.lua:18-24`). A listing with `buyer_name` still null and `date` older than the cutoff is deleted, and the item (not gil, and not the fee) is inserted into the delivery box from `AH-Jeuno` (`src/search/data_loader.cpp:957-1022`). A stack comes back as `stackSize` of the item.

### Standing at the counter

The counter's script only sends the menu. Bastok Markets is typical: `sendMenu(xi.menuType.AUCTION)` (`scripts/zones/Bastok_Markets/npcs/Auction_Counter.lua:8-9`). Menu type 3 pushes `0x04C` with command Open (`scripts/enum/menu_type.lua:7`, `src/map/lua/lua_base_entity.cpp:2784-2785`). That is a client-side menu open. The server does not record "this character is at the auction house."

The zone flag is the gate. `auction_house` is misc bit `0x0200` (`data/enums/zone_misc.yaml:21`). Cities that set it include Bastok Markets (`data/zones/bastok_markets/zone.yaml:4`), Bastok Mines, Southern San d'Oria, Port San d'Oria, Port Bastok, Windurst Woods, Windurst Walls, Lower Jeuno, Port Jeuno, Upper Jeuno, Ru'Lude Gardens, Rabao, Kazham, Norg, Tavnazian Safehold, and also Whitegate, Nashmau, Al Zahbi, both Adoulin zones, and GM Home. Each of those `zone.yaml` files lists `auction_house` in `misc`. Counters are `Auction_Counter` npcs; Bastok Markets has a row of them around (-333, -15, -52) (`data/zones/bastok_markets/npcs.yaml:1575-1578`).

A packet from anywhere in Bastok Markets is legal. Walking up to a counter is for the players who can see the bot.

`0x04E` and `0x04D` are registered on the map packet table (`src/map/packet_system.cpp:268-269`) and are not in the default rate-limit list (`settings/default/network.lua:50-63`). `dispatch` runs the handler before it returns (`src/map/packet_system.cpp:379-391`). After `send()` returns, inventory, gil, and the delivery-box container already reflect the result. That is the same pattern fishing uses when it checks `isFishing()` after the cast packet.

### NPC base price

`item_basic.BaseSell` is the vendor buyback (`sql/item_basic.sql:29`). This module already loads every item's `BaseSell` into the craft pricer (`bot_trade.cpp:352-360` and `:1214-1221`). A `BaseSell` of 0 means a vendor will not buy it, and the craft pricer treats that as "no price." Fire crystal 4096 is category Crystals, `BaseSell` 15, and its flags are not `no_auction` (`sql/item_basic.sql:3988`). This server will accept a crystal listing. Crystals are called out in the selling rules below anyway.

## 2. Existing auction brokers

Nothing in this tree posts or buys on a timer.

- The map settings named `AH_*` are the fee and the per-character cap in section 1. No broker toggle.
- `modules/custom/cpp/ah_pagination.cpp` pages Sales Status when `AH_LIST_LIMIT` is 0 or above 7. At the default of 7 it logs that it is not needed and returns (`ah_pagination.cpp:30-34`). It does not price or trade. Leave the cap at 7 so this module is irrelevant.
- The wiki describes pydarkstar as an external process that buys, sells, and restocks from its own price file (`docs/wiki/Miscellaneous-Server.md`, the pydarkstar section; the quick-start guide points at the same project). LandSandBoat does not ship it. It is not in this repo. If it were running, it would bid against these bots and list from its own list. Do not run it beside this feature.
- No `ahbroker` module, and no `auctionhouse` Lua module, turned up in the server tree.

Town strolling already walks toward ordinary npcs, including counters, because a city wander picks any visible npc within 100 yalms (`bot_ai.cpp:495` and `:617-640`). That walk does not open the house or trade.

## 3. How a bot should act

Same rule as fishing and crafting: the bot sends the client packet through `send()`, and `PacketSystem::dispatch` runs the normal handler (`bots.h:5-6`, `bot_ai.cpp:4076-4079`, `bot_trade.cpp:804-813` and `:1065-1070`). The bot does not call `ProofOfPurchase` or insert into `auction_house` itself.

Price history is the exception. A player learns it from the search server, which is another process, on a Blowfish session (`src/search/search_handler.cpp:140-180`). The module has no search socket. The history a player sees is one SQL query. The bot should run that same query from the map process: last 10 rows with `buyer_name IS NOT NULL`, for that item and stack flag (`src/search/data_loader.cpp:87-91`). That shows the bot nothing a player cannot see.

The bot must not read open floors (`buyer_name IS NULL`, the `price` column) in the first two phases. Those numbers are hidden from players. Reading them would let a bot snipe a cheap floor or undercut a player exactly.

### One trip

A new activity, beside Fish and Craft. It runs only for a free bot: activities on, not a citizen, not in a party, not recruiting, not heading out (`bot_ai.cpp:2231-2242`). One step per think, the way a craft trip walks to the guild and then synths.

1. **Choose the city.** A 75-era city that has the flag and is loaded on this process: the nation's market (Bastok Markets, Southern San d'Oria, Windurst Woods) or Lower Jeuno. Skip Adoulin and, unless the era already includes them, Whitegate. Reuse `travel` / `goToSpot` (`bot_ai.cpp:3013-3034`), including a map handoff when the city is on another process.
2. **Walk to a counter.** Pick an `Auction_Counter` in that zone and `walkTo` within a couple of yalms, the same way crafting walks to its guild npc (`bot_trade.cpp:1513-1518` area, guild anchor on the trip). The packet will succeed from anywhere in the zone. The walk is so players see a character at the house. Stand up first if sitting.
3. **Empty the delivery box** before listing more. `PostOpen`, then `Recv` and `Get` on cells until `Recv` fails, then `PostClose`. Gil merges. Returned expired items need a free slot; if the bag is full, stop the trip and do not list. Do this in the city, which is allowed (`src/map/packets/c2s/0x04d_pbx.cpp:137`).
4. **Sell, phase 1.** For one chosen stack or single: `AskCommit`, then `LotIn` with `AucWorkIndex` 0..6, `ItemWorkIndex` set to the real slot, `ItemStacks` 0 or 1, `LimitPrice` set to the computed price. After `LotIn` returns, the slot's quantity has dropped on success and is unchanged on failure (the transaction rolled back). Log the failure and stop. Do not retry in a loop on the same tick.
5. **Buy, phase 2.** One `Bid` per item, `AucWorkIndex` in 0..6, `ItemNo`, `BidPrice`, `ItemStacks`. Success is the item arriving, or gil falling by the bid. A `0xC5` with the gil still in hand means nothing was listed at or under the bid. Do not raise the bid and try again this trip.
6. **Leave.** The trip ends. The bot rests `AH_TRIP_MINUTES` before another one. It does not stay at the counter looping.

Cancel is not part of a normal trip. The fee is spent either way. Cancel only when a listing must be pulled to free one of the seven slots, and only after `Info` has filled `m_ah_history` (mind the 5 second pause). Then `LotCancel` with that slot index.

Do not send 0x04E while `isInEvent()` is true. The validator drops it.

### What each step needs

| Step | Needs |
| --- | --- |
| Travel | Zone loaded or a handoff. Bot not dead, not in an event, not in a party. |
| Delivery box | Auction-house zone. `PostOpen` before `Recv`. One queued row per `Recv`. A free slot for a returned item. Gil needs no free slot. |
| AskCommit / LotIn | Zone flag. Inventory slot, item id, stack flag, price. Gil for the fee. Item not `NoAuction`, not partly charged, not busy. Under the character cap (7) and under the bot caps below. A stack slot must already be a full stack. |
| Bid | Zone flag. Item id, stack flag, bid. Gil at least the bid. A free inventory slot. Not holding a Rare copy. A listing with floor at or under the bid. |
| History | The search-server query, run on the map DB connection. Item id and stack flag. |
| Fallback price | `BaseSell` from the table `bot_trade.cpp` already loads. |

## 4. Selling

List the bot's own surplus. Each bot sells from its own inventory, under its own name. No shared mule. A mule would be one character with seven slots, and it would not look like players using the house.

**List**

- Fish the trip caught. Rods and bait stay (`tradeKept`, `bot_trade.cpp:1267-1269`).
- Craft results, once the bot holds more than it needs for the next synths.
- Gather yield.
- Farm drops above `farmGoal` (that goal is rolled 6 through 12, `bot_ai.cpp:3647-3658`). A solo treasure pool with a free slot hands the drop over without a lot packet (`src/map/treasure_pool.cpp:487-488` and `:525-552`). The module never sends a lot packet.
- The piece `prepare` is about to `delItem` because a better piece replaced it (`bot_gear.cpp:1119-1126`). List that piece instead of deleting it, when the flags allow.

**Keep**

- Anything equipped, plus rods, bait, echo drops, silent oil, prism powder, automaton oil, and shuriken. The bag purge already treats those as kept (`bot_gear.cpp:1173`).
- `AH_KEEP` (default 3) of an item the current craft or the current `wantedItem` still uses (`bot_ai.cpp:3157-3159`, `bot_trade.cpp:1124-1130`).
- Crystals. Fire crystal can be listed on this server. Do not list them. They are the crafting currency, `BaseSell` is a poor guide to the guild price, and the coming shop job is the right place to buy them.
- Items with `NoAuction`, items with `aH` 0, partly used charged items, and items with `BaseSell` 0 that have no sale history. A zero vendor price has no floor. Wait until a real sale exists.

**How many**

One posting per trip: a full stack when the bot holds at least `stackSize` and `stackSize` is greater than 1, otherwise a single. A second posting waits for the next trip. The character cap is 7. The bot cap is lower, so a few hundred bots cannot fill the book.

**Price**

Use the last 10 completed sales of that item and that stack flag, which is everything the client shows.

- Price is the median of those sale amounts. Median, so one odd sale does not move the book.
- No history: `BaseSell * AH_NPC_FACTOR` (default 10). The first sale between a bot seller and a bot buyer, both using that number, records it, and later medians sit there.
- Floor: `BaseSell * AH_PRICE_FLOOR_MULT` (default 1). Listing under vendor buyback lets a player buy from a bot and vendor the item for a profit. Never do that. If the median is under the floor, list at the floor.
- Ceiling: `BaseSell * AH_PRICE_CEILING_MULT` (default 40) when `BaseSell` is positive. A wild history cannot post a six-figure stack of a vendor trinket.
- Undercut is 0 in the first phase. The posted floor equals the computed price. A lower floor does not show up on the history, and a bot buyer bidding the median still pays the median (`sale` is the bid). Undercutting only matters if some buyer bids the floor. With hundreds of bots, a percent undercut each trip walks the history down to the floor. Do not undercut.
- Stacks and singles have separate histories. Price a stack from stack sales. If the stack has no history and the single does, use `single median * stackSize`. That cross-over is an assumption: the server never does it. Mark it in the log when it happens.
- If the newest of the ten sales has a seller who is not in the bot pool, list at least that sale's price. A bot does not post a floor under a real player's last sale.

**Relist**

Expiry returns the item through the delivery box and keeps the fee. The next trip collects it and prices it again from the history, with the same floor. It does not get cheaper because it failed. Phase 3 may apply one stale cut, once, still not under the floor.

**The bag purge**

`restock` deletes ordinary loot once fewer than 5 slots are free, and it skips a bot who is fishing, gathering, or crafting (`bot_gear.cpp:1168-1171`, `bot_ai.cpp:3162-3167`). An auction trip has to be on that skip list too. Otherwise the goods are deleted on the way to the counter. After the trip, anything still over the keep-count can be deleted as today, or held for the next trip. Prefer holding it. Deleting a stack the house would have sold is how the shelf stays empty.

## 5. Buying

Off until phase 2. The server matches the cheapest eligible floor and charges the bid. Rules follow from that.

- Bid the same median used for selling, plus `AH_BID_PREMIUM` percent (default 0). Do not bid the fallback and the median in the same week for the same item: if history exists, history wins.
- No history: bid `BaseSell * AH_NPC_FACTOR`, the same number a seller would post, so the first sale clears.
- Never bid above the ceiling. Never spend gil that would leave the bot under `AH_GIL_RESERVE` (default 10,000). One trip spends at most `AH_BUY_BUDGET` (default 50,000).
- One bid per item per trip. A miss means the floors are above the bid. Wait for a later history. Raising the bid to force a purchase is how a single high floor becomes the new median.
- While any real player is online, leave `AH_PLAYER_RESERVE` listings of that item (default 1) unbought. The reserve is counted from the category-style query (open rows for that item and stack flag). This is a count, not the hidden floors.
- Skip crystals. Skip `NoAuction`. Skip an item the bot already holds if it is Rare.

**Gear.** `planGear` already chooses the piece: highest required level the job and race can wear, item level 0, not GM-only, scored by the job's stats, weapons by damage per delay (`bot_gear.cpp:157-161` and `:223-268`). The buy list is those sixteen item ids, plus the ammo id stored on the bot (`bot_gear.cpp:1078`). Buy a piece only when the bot does not already have it. After a job change, `regear` rebuilds the plan (`bot_gear.cpp:1039` area, `JOB_CHANGE` in `bot_gear.cpp:484` and `:775`). Buy for the plan after the change, and sell the piece that came off.

Gear is handed out today with `addItem`, and the old piece is deleted (`bot_gear.cpp:1119-1126`). Turning on `AH_BUY_GEAR` without stopping that grant means the bot buys a piece and also receives it free. When the setting is on, skip `addItem` for an id that is already in the bag from a purchase. If the bid fails, keep the grant. A bot should not stand around unequipped because the house was empty.

**Materials.** `wantedItem` is the cheapest missing synth ingredient (`bot_trade.cpp:1124-1130`). Buy it only when no loaded mob drops it, so the farm trip stays the first source (`bot_ai.cpp:3624-3664`). One stack, inside the budget.

**Food and ammo.** When `AH_BUY_AMMO` is on, bid for one stack of `bot.ammoId` before `restock` grants a stack (`bot_gear.cpp:1183-1186`). If the stack arrives, skip that grant. Medicines stay granted. Food for eating is a later add: the module does not buy food from npcs today, and phase 2 should not invent a food list. Assumption: ammo is the consumable that matters first, because restock already knows the id.

**A real player's listing.** Buying it is allowed and wanted. Their name on the sale is a normal player sale, and they get the gil in their delivery box. The bid is still the median, so a player who posted under the median is paid the median (the trigger pays `sale`, which is the bid). A player who posted above the median is not bought. That is "buy the reasonable ones." There is no second-bid auction to outbid. The way a bot outbids a player is by paying more than the going sale and writing that number into the history. The premium default of 0 is what prevents it.

**Obvious need.** While a real player is online, also skip a gear bid when all of these are true: the item is equipment, its required level is within `LEVEL_WINDOW` of that player's level (the module already has this window, `bot_module.cpp:1007`), `planGear` for that player's job and race would choose it or an item in the same slot, and it is the last listing of that item. The player may be shopping for the upgrade. The reserve of one covers the common case. This extra skip covers the last piece of job gear.

## 6. Economy guards

| Setting | Default | Effect |
| --- | --- | --- |
| `bots.AH_ENABLED` | false | Master switch. False means no trip, no packet, no gil grant. |
| `bots.AH_LISTINGS_PER_BOT` | 2 | Open listings for one character. The server cap of 7 still applies. |
| `bots.AH_LISTINGS_PER_ITEM` | 3 | Open bot listings of one item, singles and stacks counted apart, across the whole pool. |
| `bots.AH_LISTINGS_TOTAL` | 400 | Open bot listings of every item. Past this, trips collect gil and do not post. |
| `bots.AH_PLAYER_RESERVE` | 1 | Listings of an item left unbought while a real player is online. |
| `bots.AH_TRIPS_PER_MINUTE` | 4 | How many bots may start a trip in a minute, so one city is not a parade and the book is not rewritten every tick. |
| `bots.AH_TRIP_MINUTES` | 30 | Rest after a trip, per bot. |
| `bots.AH_KEEP` | 3 | Held back from listing for craft and farm. |
| `bots.AH_NPC_FACTOR` | 10 | No-history price, times `BaseSell`. |
| `bots.AH_PRICE_FLOOR_MULT` | 1 | Floor, times `BaseSell`. |
| `bots.AH_PRICE_CEILING_MULT` | 40 | Ceiling, times `BaseSell`. |
| `bots.AH_UNDERCUT` | 0 | Percent under the median. Leave at 0. |
| `bots.AH_GIL_RESERVE` | 10000 | Gil a buyer will not spend below. |
| `bots.AH_BUY_BUDGET` | 50000 | Gil one buy trip may spend. |
| `bots.AH_BID_PREMIUM` | 0 | Percent over the median a buyer may bid. |
| `bots.AH_FEE_RESERVE` | 1000 | Do not list if gil after the fee would sit under this. |
| `bots.AH_CENSUS_MINUTES` | 10 | Matches the free-bot census period. |

The per-item cap is the one that keeps a single ore from showing dozens of identical bot listings. The total cap is the one that keeps the category query light. `GetAHItemsToCategory` joins the live table (`src/search/data_loader.cpp:159-170`).

**Kill switch.** `AH_ENABLED` false. Checked at the start of the trip, the same way `ACTIVITIES` gates fishing (`bot_trade.cpp:1304`). In-flight listings are left to expire on their own. The switch does not cancel them and does not refund fees.

**Census.** The free-bot line is every 10 minutes (`bot_ai.cpp:99`, logged at `bot_ai.cpp:3061-3062`): `bots: free bots: solo N, farm N, ...`. Add a sibling, same period, even when the switch is off so a quiet house is visible:

`bots: ah: trips N, listed N, bought N, gil out N, gil in N, fees N, failed N, open N, players online N`

`gil out` is bids plus fees. `gil in` is delivery-box gil actually taken. `open` is rows with `seller` in the pool and `buyer_name` null. Per-trip lines, in the fishing style (`bot_trade.cpp:1338`): `bots: <name> lists 12 copper ore at 800` and `bots: <name> buys 1 brass rod for 1200`. A failure names the reason: fee, cap, no slot, no listing, zone.

**Gil sink.** The fee is burned. At the defaults a 10,000 gil single costs 101 gil. Bots relisting the same goods forever tax themselves. The trip rest, the per-bot cap of 2, and "do not relist cheaper" keep that tax small. It is useful as a sink. It is not a reason to refresh listings daily.

## 7. Real players first

What a player sees: categories with a count, then ten sales with names and prices. Bot names appear in that list. That is the house looking used. Do not hide the names behind one broker character.

What bots do when a player has listed:

- Buy it when the floor is at or under the median, the reserve still leaves one, and the gear-need skip does not apply. The player is paid the bid, in their delivery box, from `AH-Jeuno`.
- Leave it when the floor is above the median. Do not "help" by bidding the floor.
- Post this bot's own copy at the median or at the player's last sale, whichever is higher, and never under `BaseSell`.
- Stop buying that item for the rest of the minute if a sale in the last ten has a buyer who is not in the pool. A player just bought one. Let the next one sit.

A player posting at 1 gil is paid the bot's median bid, and the history stays at the median. The crash happens only if a bot bids 1 gil. The bid rule is what prevents the crash, not the floor.

## 8. Interplay

**Z1 farm.** Farm still fills `wantedItem` and craft ingredients from mobs. The auction trip sells the surplus over the goal. It does not buy an ingredient a loaded mob drops. The bag purge has to wait until the surplus is listed or deliberately kept.

**Z2 fish and craft.** Those trips produce the goods. They keep the bag from being purged while they run. The auction trip is another producer-side trip: it does not start during a fish, craft, or gather, and those do not start during it. Fish, rods, and bait stay kept. Crystals stay in the bag for synths. A craft that is short an ingredient still sets `wantedItem` and farms. Buying that ingredient is phase 2 and only when the farm cannot.

**Shop job SH.** Not in this module. The free-bot comment already says nothing sells to an npc (`bot_ai.cpp:3162`). SH should be the npc counter: vendor trash under the auction floor, buy crystals and the ingredients guilds sell, and never vendor an item the auction trip is about to list. Auction handles player-visible goods. SH handles the npc. If both can sell the same stack, the auction trip wins when a history or a `BaseSell` floor exists, and SH gets the rest.

**Job change.** `JOB_CHANGE` keeps each job's level and regears on the new main (`bot_gear.cpp:481-484`). The piece that comes off is a sell candidate. The piece the new plan wants is a buy candidate in phase 2. Do not list the new plan's item. A bot under `SOLO_BELOW` on a fresh job is in a starter area (`bot_ai.cpp:3590-3620`) and should finish that before an auction trip. Citizens never take the trip. They do not fish, farm, or craft (`bot_ai.cpp:2234`).

**Parties.** A bot in a party, or about to leave town with one, does not detour to the house. Same cut fishing already uses.

## 9. Phases

### Phase 1 — sell and collect

Smallest useful step. Bots post fish, craft results, gather yield, farm surplus, and replaced gear. They collect sale gil and expired returns. They do not bid.

Settings that matter, and the defaults to ship:

- `AH_ENABLED` false until the owner turns it on.
- `AH_SELL` true.
- `AH_BUY` false, `AH_BUY_GEAR` false, `AH_BUY_MATS` false, `AH_BUY_AMMO` false.
- Caps, trip rate, keep, factor 10, floor 1, ceiling 40, undercut 0, fee reserve 1000, census 10 minutes. As in the table.
- `AH_START_GIL` 0. See the open question. With 0, a bot at 0 gil collects and does not list.

Done when a crafting bot's surplus shows up as one listing at a sane price, the seller later has the gil, and the census line moves.

### Phase 2 — buy

Turn on `AH_BUY`. Then, one at a time, `AH_BUY_MATS`, `AH_BUY_AMMO`, `AH_BUY_GEAR`. Gear last, because it changes `prepare`. Budget, reserve, premium 0, and the player reserve apply. A failed bid falls back to the existing `addItem` grant for gear and ammo.

### Phase 3 — tighter pricing

Still no reading of hidden floors unless the owner answers that question.

- `AH_STALE_CUT` 10. A pile that came back from expiry may be listed 10% under the median, once, and not under the floor.
- `AH_UNDERCUT` stays 0 against a history whose newest seller is a real player.
- Per-item median can ignore bot-to-bot sales when a real player's sale is among the ten. Use the player's sale if it is the newest real one, and the full median otherwise. This keeps a closed loop of bots from drifting away from the price a player just paid.

## 10. Risks and open questions

**Starting gil.** Creating a bot inserts `char_inventory` with the defaults: slot 0, item 65535, quantity 0 (`bot_pool.cpp:150-151`, `sql/char_inventory.sql:6-11`). Nothing in the module adds gil. The listing fee is at least 1 gil, so phase 1 lists nothing until a bot has gil. Question for the owner: grant `AH_START_GIL` once per character (suggested 5,000, stored so it never grants again), or wait for some other gil source. A repeating grant is a gil printer. Mob gil was not traced for this study. Item drops do reach a solo bot through the treasure pool without a lot packet.

**May bots buy from real players?** The design says yes, at the median, leaving one listing, and never by raising the bid. That is the part that makes a player's crafting worth posting. Confirm before phase 2. The opposite (bots buy only from bots) leaves player listings unsold on a server where bots are almost the whole population.

**May bots see open asking prices?** The client does not. Phase 1 and 2 must not. Seeing them would let bots pick off underpriced player listings for a bid of exactly that floor, which is the sniping this design avoids. It is also the only way to avoid overpaying a floor that sits under the median. The overpay goes to the seller. When the seller is a player, it is a bonus. When the seller is a bot, it stays inside the bot economy. That bias is acceptable.

**Crystals on the house.** This server allows at least fire crystal. The design refuses. Confirm if the owner wants a crystal market. A few hundred bots listing crystals will set a price that either undercuts the guild or drains bot gil into a loop.

**Fees and expired stock.** A listing that does not sell costs the fee and comes back three days later. Bots that post `BaseSell * 10` into an empty history, and never buy, will burn fees until phase 2 or a player bids. Acceptable at two listings per bot. Watch `fees` against `gil in` on the census.

**History poisoning.** One bug that bids 1 gil, or posts a floor of 1 and then bids the floor, becomes the median. The floor-at-`BaseSell` rule and the bid-at-median rule are the guard. A test should assert both on a fake history before the switch is turned on.

**Bag purge and replaced gear.** If phase 1 ships the trip but leaves `restock` deleting loot, the trip will usually find an empty bag. The purge skip and the "list the replaced piece" change are part of phase 1, not a later cleanup.

**Seven slots and pagination.** Stay at `AH_LIST_LIMIT` 7. Do not enable `ah_pagination` for bots.

**pydarkstar.** If it is running on the live database, turn it off before `AH_ENABLED`. The two will buy each other's stock.

**Character delete.** Pool characters that are recreated lose their listings and their uncollected gil (`sql/triggers.sql:82-83`). Collect before any pool wipe.

**Search-server load.** Category browse joins every live listing. The total cap of 400 is there so a player opening Smithing does not wait on thousands of bot rows. If the census `open` climbs toward the cap every day, lower `AH_LISTINGS_PER_ITEM` before raising the cap.

**Assumption.** A stack with no sales and a single with sales is priced at `single median * stackSize`. The server keeps those histories apart and does not fill one from the other.

**Assumption.** `AucWorkIndex` may be 0 on list and bid. The server checks the range and then ignores it for those two commands. If a future validator starts requiring the sales-status slot, listing will need an `Info` first.

**Assumption.** Delivery-box commands sent one after another in one think work, because `dispatch` finishes `PostOpen` before the next `Recv`. If a command is ever deferred, the trip has to wait a tick between them and watch the container type.

**Not confirmed.** Flags on every crystal, only fire crystal 4096. Mob-gil payout into a bot inventory. Whether the built binary includes `ah_pagination`. The client’s exact `AucWorkIndex` on a retail LotIn packet.
