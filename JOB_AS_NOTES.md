# Job AS notes (2026-11-27)

The auction house on Freetail is the storehouse (`modules/storehouse/storehouse.cpp`). A deposit pays immediately, the typed price is ignored, there is no fee, and the row is `seller = 0`, `seller_name = 'Storehouse'`, dated far in the future. A bid below the stock price is refused; a higher bid still pays only that price. `AH_ENABLED` false is unchanged: no trip, no packet, and the price table is not read.

This tree was not compiled. The manager compiles. The game was not launched.

## What the test server has shown

The only auction soak in hand is the one in `JOB_AS.md`:

```
16:47:02 Jesia takes up auction (surplus) at Southern San d'Oria
16:47:04 Jesia lists 12 Earth Crystal at 600 / Jesia stops auction: listed
16:47:04 [Storehouse] Jesia (663) deposited earth_crystal stack x12 for 1512 gil (stock 0 -> 1)
```

Jesia's 600 is the old player-book ceiling, not a storehouse price. Earth crystal (`item_basic` 4099) has `BaseSell` 15, and `AH_PRICE_CEILING_MULT` 40 clamps the listing to 600. The stack row in `freetail_storehouse_prices` is base 2000, floor 400, ref_stock 5, deposit_cap 0. Stock went 0 to 1, so the payout is the price at stock 1, then 90%:

```
step    = min(100, 100 * 1 / 5) = 20
price   = max(400, 2000 * (125 - 20) / 125) = 1680
deposit = 1680 * 90 / 100 = 1512
```

That is the 1512 the storehouse paid. The bot recorded a listing at 600, added nothing to `gil in`, and left `open` as if a collect were still coming. There was no fee and no delivery-box row.

A fuller test-server report is pending. `modules/bots/EVIDENCE.md` (same day, map.out) is call-for-help and party follow. It does not mention the auction house. `EVIDENCE_0814.txt` in this repo has no auction lines. There is no `map.out` in this tree.

## Changes

Packets are still `send()` of `0x04E` (and `0x04D` only when the delivery box already has a row). Nothing here writes `auction_house` or gil. The house is on only when `freetail_storehouse_prices` has rows and the module has cleared the four fee settings (`map.AH_BASE_FEE_SINGLE`, `map.AH_BASE_FEE_STACKS`, `map.AH_TAX_RATE_SINGLE`, `map.AH_TAX_RATE_STACKS`). The module does that in OnInit after it loads the table. A missing module, a disabled module, or an empty table leaves the player book.

### `bot_auction.cpp`

- `houseKey`, `loadHouse`: the price table, read once, the same snapshot the module keeps from boot. A missing table is remembered and not selected again. A failed lookup waits an hour. The first successful load logs `bots: storehouse prices loaded (N rows). A deposit is paid immediately`.
- `387` `priceAt`, `396` `depositAt`: the module's curve. Deposit is 90% of the price at stock+1, then `deposit_cap` when that cap is not 0, and at least 1 gil.
- `stockOf`: `seller = 0` and `seller_name = 'Storehouse'` and `buyer_name IS NULL`. A "Price now" history row has a buyer name, so it is not stock. The `price` column is not selected. The count is cached per item and stack for `kBookFor` (60 seconds). Gear, ammo, and activity-roll checks reuse it. A bid and a deposit quote read it again.
- `426` `housePay`: the payout a deposit should receive. `440` `houseBuy`: the price a bid must offer. No row, an unreadable stock count, or stock at or under `AH_PLAYER_RESERVE` means do not bid.
- `467` `priced`: with the table loaded, the item is sellable only when some form has a row. `BaseSell` alone no longer qualifies, because the storehouse refuses anything it has no row for.
- `601` `formOk`, `611` `postPrice`: the quote for one form. Player book still uses `quoteFor`.
- `canPost`: that form must be accepted. Listing caps are not applied to a deposit, and a trip still posts one stack or one single. `AH_LISTINGS_PER_BOT` (default 2) is how many of those upcoming deposits `auctionProtects` holds back from the vendor, the bazaar, and the purge. The rest is not held. The book caps are not used for that, because a deposit creates no bot listing.
- `905` `choosePost`: same cap skip. One stack or one single per trip is unchanged.
- `1002` `listOne`: no fee check and no `AH_FEE_RESERVE` while the storehouse is on. Success is the slot quantity dropping. Gil in is the inventory delta across the two packets, which is the payout (`earn` inside LotIn, fee 0). The log is `bots: <name> deposits <qty> <item> for <gil>` and the stop reason is `deposited`. `listed` still counts that deposit. `fees` and `gil out` do not move. `open` does not include the new row.
- `1096` `bidPrice`: the stock price from `houseBuy`, with no median and no `AH_PRICE_CEILING_MULT` clamp. `1189` `offerFor` does not use the player-listing count for those rows. Every house row is seller 0, so that count would treat the whole shelf as player listings.
- `1370` `buySome`: the price is read again at send time. Stock at the reserve sends no Bid. `AH_GIL_RESERVE` and `AH_BUY_BUDGET` still apply to whatever the shelf costs now.
- `1585` `auctionChargesFee`: false while the table is loaded.
- `1711` `onAuctionTrip`: the delivery box is opened only when a row is already waiting. A deposit does not create one.

`auctionCensus` is the same line. `open` is still bot-owned unsold rows (`seller` in `bot_pool`). Storehouse stock is not in that number.

### `bot_ai.cpp`

- `3961` The `AH_MIN_GIL` gate runs only when `auctionChargesFee()` is true, and only after `AH_ENABLED` has already allowed the weight. A deposit pays the bot, so an empty wallet can still sell. A bid still has to clear `AH_GIL_RESERVE`.

### `bots.h`

- `596` The Auction activity deposits when the table is loaded.
- `1587` `auctionChargesFee`.

### `settings/bots.lua.example`

Comments only. No new keys, no changed defaults. `settings/bots.lua` was not edited. A missing key keeps the default.

## Test plan

Leave `AH_ENABLED` false for a first boot. After `AH_CENSUS_MINUTES` the census line is the old one, all zeros except players online. There is no `storehouse prices loaded` line, no `takes up auction` line, and no `0x04E`.

Then set `AH_ENABLED` true and restart, or reload settings if this build picks that up. The first auction check logs `bots: storehouse prices loaded (N rows). A deposit is paid immediately`. N is the row count of `freetail_storehouse_prices` (singles and stacks are separate rows).

**Deposit.** Use one online pool bot that can reach a city counter, with a full stack of earth crystals (4099) above `AH_KEEP`, and no other surplus that sorts first. The stack has to be in the live inventory.

```sql
SELECT base, floor, ref_stock, deposit_cap
FROM freetail_storehouse_prices WHERE itemid = 4099 AND stack = 1;

SELECT COUNT(*) FROM auction_house
WHERE itemid = 4099 AND stack = 1 AND seller = 0 AND seller_name = 'Storehouse' AND buyer_name IS NULL;
```

With that count at 0, the next surplus trip should log, in order:

- `bots: <name> takes up auction (surplus) at <city>`
- `bots: <name> deposits 12 Earth Crystal for 1512`
- `bots: <name> stops auction: deposited`
- `[Storehouse] <name> (...) deposited earth_crystal stack x12 for 1512 gil (stock 0 -> 1)`

Gil in inventory rises by 1512 on that trip, not on a later collect. There is no fee. Census: `listed` at least 1, `gil in` includes 1512, `fees` unchanged, `open` unchanged. The new row is `seller = 0`, `seller_name = 'Storehouse'`, `buyer_name` null. It is not a bot listing.

A second stack, with stock already 1, pays 1224: price at stock 2 is `2000 * 85 / 125 = 1360`, and 90% of that is 1224. The bot log and the storehouse log should name that amount, not 600 and not 1512.

An item with no row in `freetail_storehouse_prices` is not deposited. The bazaar or an NPC may take it. A refused LotIn logs `skips the auction house: refused`.

**Buy.** `AH_BUY` and one of `AH_BUY_MATS`, `AH_BUY_AMMO`, `AH_BUY_GEAR`, as in the AH2 plan. The bid is the stock price, not a sale median.

```sql
-- stock of the form the bot would buy. Leave it at AH_PLAYER_RESERVE + 1 or more.
SELECT COUNT(*) FROM auction_house
WHERE itemid = <item> AND stack = <0 or 1> AND seller = 0 AND seller_name = 'Storehouse' AND buyer_name IS NULL;
```

Stock at or under `AH_PLAYER_RESERVE` (default 1): no `bids` line for that item. The last unit stays. With `PLAYER_ITEMS` off, gear and ammo then fall back to the grant, same as a miss. Stock above the reserve, and a price that fits `AH_BUY_BUDGET` and leaves `AH_GIL_RESERVE`: `bots: <name> bids <qty> <item> at <price>`, then `bought`. Gil falls by that price (the server charges the price, not a higher bid). Census `bought` and `gil out` rise by the gil that left. A price that does not fit the budget sends no Bid.

**Off switch.** `AH_ENABLED` false again: no further deposits, no bids, and bazaar, NPC sell, and the bag purge ignore the house, as before.

## Assumptions

- The table plus the four zeroed fee settings is the switch. The module sets those fees at map start, after it loads the table, so the bot and the module agree. The bot keeps that first copy and does not reload it. A server with no table, or with the fees still at the player-book defaults, keeps median, fee, caps, delivery-box collect, and `AH_MIN_GIL`.
- Gil in on a deposit is the inventory delta. The storehouse pays with `earn` before LotIn returns, and the fee settings are 0, so that delta is the payout. The number in the bot log is that delta, not the price typed into the packet. The packet still carries the expected payout; the module ignores it.
- `listed` counts completed deposits as well as player-book listings. `open` does not count deposits. A deposit has nothing to collect.
- The delivery box is still emptied when it already holds a row (mail, or a sale from before the storehouse). That is not how a new deposit is paid, and an empty box sends no `0x04D` while the storehouse is on.
- `AH_PLAYER_RESERVE` on the storehouse is units left on the shelf, per item and per form (single or stack). One bid takes one unit, so the bot bids only when stock is greater than the reserve. It is not the old count of sellers outside `bot_pool`. Two bots can both read `reserve + 1` and both buy; the check is not a lock.
- A storehouse bid is not clamped to `BaseSell * AH_PRICE_CEILING_MULT`. The budget and the gil reserve are the caps. No row for that form means do not buy, and the old grant path stands when `PLAYER_ITEMS` is off.
- Listing caps, `AH_FEE_RESERVE`, and `AH_MIN_GIL` belong to the player book. They do not decide whether a deposit is sent. `AH_LISTINGS_PER_BOT` does limit how many surplus stacks are kept for the next deposits, so the bag does not wait on a 30 minute trip for every stack. One deposit per trip, `AH_TRIPS_PER_MINUTE`, and `AH_TRIP_MINUTES` still limit how fast surplus moves.
- Surplus rules are unchanged: `AH_KEEP`, craft materials, `wantedItem`, an unfinished `farmGoal`, equipped gear, and `blocked` items stay out of the deposit. Crystals the craft uses are kept up to `AH_KEEP`; a stack above that can be deposited, which is what the earth-crystal soak already did.
- An item the table does not price is not held for a deposit. The bazaar and an NPC may take it. A craft material, the wanted item, and an unfinished farm item are still kept, including from the bag purge, which has no keep of its own.
- Old player-to-player rows are not stock and are not what a Bid buys. The storehouse only sells its own rows. This job does not cancel the old ones. The search server's expiry still applies to rows whose date is not the storehouse's far-future date.
- The `price` column of an open row is still not read. Stock is a count. The curve uses the price table.

## Review fixes

- `bot_auction.cpp:1459` important: fixed. The craft, wanted, and unfinished-farm keep in `auctionProtects` now runs before `priced()`, so a material with no storehouse row is still kept from the bag purge.
- `bot_auction.cpp:783` important: fixed. A deposit is still uncapped, but in house mode `auctionProtects` holds back only the next `AH_LISTINGS_PER_BOT` deposits (default 2), in the order `choosePost` would send them. The rest can go to a vendor or the purge.
- `bot_auction.cpp:334` important: fixed. `houseOn()` also requires `map.AH_BASE_FEE_SINGLE`, `AH_BASE_FEE_STACKS`, `AH_TAX_RATE_SINGLE`, and `AH_TAX_RATE_STACKS` to be 0, which the module sets only after it loads prices. Rows with the player-book fees stay on the player book.
- `bot_auction.cpp:1376` important: fixed. The price table is loaded once and kept, matching the module's boot copy, so a later edit cannot make the bot bid a different price or deposit a row the module does not know.
- `bot_auction.cpp:407` nit: fixed. `stockOf` is cached per item and stack for `kBookFor`, the same way `playerOpen` is, and it queries again only when `fresh` is true (the bid at send time, and the deposit quote).
- `bot_auction.cpp:341` nit: fixed. A missing table is detected with `information_schema` and not queried again, so the log is not a "doesn't exist" error every minute. A failed lookup waits an hour. `houseOn()` also skips the read when the fees are not 0.
- `bot_auction.cpp:1174` pre_existing: not a bug. `charutils::getItemCount` already sums every container from 0 to `MAX_CONTAINER_ID`, the same containers the storehouse searches, so a Rare in the Mog Safe makes `offerFor` offer nothing.
