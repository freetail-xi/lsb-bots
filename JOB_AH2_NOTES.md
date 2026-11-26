# Job AH2 notes (2026-11-26)

Phase 2 buys on the phase 1 auction trip. Bids go out as client packet `0x04E` `Bid` through `send()`. Nothing here writes `auction_house` or gil. `AH_ENABLED` and `AH_BUY` both default to false. With either off, no bid is sent, `prepare` still grants gear, and `restock` still grants ammo. Phase 1 listing and delivery-box collection are unchanged.

There is no starting-gil grant. A bot spends only gil it already holds.

## Changes

### `bot_auction.cpp`

- `152` `buying()`: `AH_ENABLED` and `AH_BUY`.
- `870` `buyEligible`: not a citizen, not in a party, level at least `SOLO_BELOW`, and a city the trip can reach. Otherwise the grant stands.
- `887` `bidPrice`: median of the last 10 completed sales of that item and stack flag. No sales means do not buy (no `BaseSell * AH_NPC_FACTOR` bid, and no single-to-stack crossover). The bid is never raised. When `BaseSell` is positive it is cut down to the phase 1 ceiling, `BaseSell * AH_PRICE_CEILING_MULT` on the listing. Open floors are not read.
- `911` `playerOpen`: count of open rows whose seller is not in `bot_pool`. The `price` column is not selected. Cached 60 seconds for the grant check, and read fresh when a trip is about to bid.
- `954` `offerFor`: skips `NoAuction`, `aH` 0, a Rare the bot already holds, and a full inventory. The bid has to fit in `AH_BUY_BUDGET` and leave at least `AH_GIL_RESERVE`. If the real-player open count is from 1 through `AH_PLAYER_RESERVE`, there is no bid, so one bid cannot take the last player listing.
- `995` `matOffer`: one stack of `wantedItem`, and only when `canFarmItem` is false. A crystal is bought when it is that missing ingredient. A stack the bot already holds is not missing.
- `1021` `ammoOffer`: one stack of `bot.ammoId` when the bot holds none. A miss sets `ahAmmoMiss` so `restock` grants the stack.
- `1035` `gearOffer`: one single of `nextGearBuy`. A miss sets `ahMissGear` and `regear` so the next `prepare` grants it.
- `1064` `placeBid`: `Bid` with `AucWorkIndex` 0, `ItemNo`, `BidPrice`, `ItemStacks` 0 for a stack and 1 for a single. Logs `bots: <name> bids <qty> <item> at <price>`, then `bots: <name> bought` or `bots: <name> no match`. Success is the item count rising, or gil falling by the bid. One send per item. No second price.
- `1094` `wantsBuy`: a trip may start for a bid when there is nothing to list and nothing in the delivery box.
- `1113` `buySome`: materials, then ammo, then gear, sharing `AH_BUY_BUDGET`. A landed bid adds to census `bought` and `gil out` (the gil that actually left, on top of listing fees). A trip that does not land the gear or ammo bid falls back to the grant.
- `1237` `auctionHeldGear`: the item id `prepare` must not `addItem`. 0 when the switch is off or a bid is not available.
- `1247` `auctionHoldsAmmo`: `restock` skips the ammo grant. False during `AH_TRIP_MINUTES`, so an empty slot is not held through the rest.
- `1261` `auctionGrantLate`: ten minutes after the hold starts, if no bid has landed and the bot is not already on the trip, the grant stands.
- `1313` `startAuction`: a buy is a reason to walk, logged as `buy` when there is no surplus and no delivery. `surplus` and `delivery` stay the phase 1 words.
- `1434` after the delivery box and the one listing, `buySome`. A full bag that stopped collection does not bid.
- `1450` `auctionCensus`: the same line as phase 1. `bought` and `gil out` now move when a bid lands.

### `bot_ai.cpp`

- `3882` `canFarmItem`: a loaded mob in this bot's farm level window drops the item. That is the same window `startFarm` uses. No such mob means the material bid is allowed.

### `bot_gear.cpp`

- `1050` `nextGearBuy`: the first piece of the same plan `prepare` equips that the bot does not hold. The ammo slot is not included. A Puppetmaster's Animator is included; the oil stays on the ammo bid.
- `1110` a landed or granted piece clears `ahMissGear`.
- `1116` while `auctionHeldGear` returns that id, `prepare` does not `addItem` it and does not delete the piece already worn. The hold lasts ten minutes, then `ahMissGear` makes the next `prepare` grant it.
- `1285` `auctionGrantLate`.
- `1287` `AH_BUY_AMMO` false, a miss, or the ten minutes having passed, keeps the ammo `addItem`. While a bid is still expected, that grant is skipped.

### `bots.h`

- `208` the Auction activity also bids when `AH_BUY` is on.
- `421-424` `ahMissGear`, `ahAmmoMiss`, `ahGearBy`, `ahAmmoBy`.

### `settings/bots.lua.example`

- `79-82` `AH_BUY`, then `AH_BUY_MATS`, `AH_BUY_AMMO`, `AH_BUY_GEAR`. All false.
- `86` `AH_PLAYER_RESERVE` 1.
- `94-95` `AH_GIL_RESERVE` 10000, `AH_BUY_BUDGET` 50000.

Every new key is read with `settingOr`. `settings/bots.lua` was not edited. A missing key keeps the default above.

## Test plan (M1RV)

This tree was not compiled. The checks below are what to run on a map that builds this module.

Leave `AH_BUY` false for a first boot, with `AH_ENABLED` either way. After `AH_CENSUS_MINUTES` the census line is unchanged from phase 1, and `bought` stays 0. There is no `bids` line. A bot that levels still receives its gear and ammo from `prepare` and `restock`. No new `Bid` traffic.

Then set `AH_ENABLED = true` and `AH_BUY = true`. Turn on one buy switch at a time, in this order: `AH_BUY_MATS`, `AH_BUY_AMMO`, `AH_BUY_GEAR`. Restart, or reload settings if this build picks that up.

Give one online pool bot gil above `AH_GIL_RESERVE` plus the bid, and a free inventory slot. The gil has to be in the live inventory (`!additem` or a relog), not only in SQL, if the bot is already online.

```sql
SELECT quantity FROM char_inventory WHERE charid = <charid> AND slot = 0;

SELECT itemid, stack, sale, buyer_name
FROM auction_house
WHERE itemid = <item> AND buyer_name IS NOT NULL
ORDER BY sell_date DESC
LIMIT 10;
```

No completed sales of that item and stack flag: the bot does not bid it. Ammo and gear are granted as before. A material with no history is not bought.

**Materials.** Set `AH_BUY_MATS = true`. Pick a crafter whose `wantedItem` is set (the log line is `bots: <name> needs <item>`), where no loaded mob in that bot's farm window drops it. A crystal is a valid choice. Seed at least one completed stack sale so the median is a real price, under the ceiling, and under the bot's spare gil (`quantity - 10000`, and at most 50000). Leave either no real-player listing, or at least two open real-player listings of that same item and stack flag. Do not read those rows' `price` to decide the test bid; the bot will not either.

Expected, on the next auction trip:

- `bots: <name> bids <stack size> <item> at <median>`
- `bots: <name> bought` when a listing's floor is at or under that bid
- `bots: <name> no match` when every floor is above it

The bid is not repeated at a higher price on that trip. On a buy, inventory gains the stack, gil falls by the logged price, and the seller's `delivery_box` gains item 65535 for that amount from `AH-Jeuno`. Census `bought` and `gil out` both rise by that bid. `gil out` also still counts listing fees.

With exactly one open listing whose seller is not in `bot_pool`, there is no `bids` line for that item.

**Ammo.** Set `AH_BUY_AMMO = true` and take the planned ammo out of the bag so the slot is empty (`!delitem`, then wait for restock). With stack sale history and gil room, the next trip bids one stack before `restock` grants one. `bought` means the stack is in inventory and `restock` only equips it. `no match`, or ten minutes with no trip, means `restock` grants the stack as it did in phase 1. During `AH_TRIP_MINUTES` after a trip, an empty slot is granted rather than held.

**Gear.** Set `AH_BUY_GEAR = true`. Remove the next piece `prepare` would add (the first empty slot in the plan, not ammo). With single-item sale history, the trip bids quantity 1. The piece already worn stays on until the new one arrives. `bought`: the next `prepare` equips it and does not `addItem` a second copy. `no match`: the next `prepare` grants it. A bot under `SOLO_BELOW`, in a party, or a citizen is granted the piece and does not bid.

A bid that would leave the bot under 10000 gil, or that exceeds the 50000 gil left in the trip budget, is not sent. Materials are priced first, then ammo, then gear.

## Assumptions

- The bid is the median only. `AH_BID_PREMIUM` is not a setting. The phase 1 floor and the "not under a real player's newest sale" rule stay on listings. They do not raise a bid.
- No sale history means do not buy, including a stack whose only history is single sales. Sellers may still post that stack from the single median.
- The ceiling is the phase 1 ceiling: `BaseSell * AH_PRICE_CEILING_MULT` on the whole listing, not times the stack size. A median above it is cut down to the ceiling. It is not retried higher.
- The player reserve counts open rows with a seller outside `bot_pool`. It does not look at `price`. If that count is greater than zero and at most `AH_PLAYER_RESERVE`, the bot does not bid that item on that trip, because the cheapest floor is hidden and one bid might be the player's last listing. Zero player listings does not block a bid.
- "Can't farm it" is `canFarmItem`: no loaded mob in the bot's own farm level window drops `wantedItem`. A mob outside that window does not block the purchase. Crystals are not excluded when they are `wantedItem`.
- Gear and ammo are withheld only while a bid is actually available. A miss, a trip that does not land the item, or ten minutes without one, restores the `addItem` grant. The old gear stays equipped during the wait. Ammo is not held across the post-trip rest.
- One bid per item per trip, in the order materials, ammo, gear. The same item is not bid twice.
- `AucWorkIndex` 0 is accepted on Bid. The server range-checks it and the item comes from `ItemNo`.
- The design's extra gear-need skip (a real player's level and job would want the last listing) and the one-minute pause after a real player buys are not in this job. The reserve above is the player-listing guard that is.
