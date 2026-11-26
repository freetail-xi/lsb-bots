# Job AH1 notes (2026-11-26)

Phase 1 only. Bots list one stack or one single per trip and collect the delivery box. They do not bid. `AH_ENABLED` defaults to false. With that switch off, no trip starts, no 0x04D or 0x04E is sent, and bazaar, NPC sell, and the bag purge behave as they did before this job.

## Changes

### `bot_auction.cpp` (new)

Packets go through `send()`. Nothing here writes `auction_house` or gil.

- `119` `selling()`: `AH_ENABLED` and `AH_SELL`.
- `140` `keepAll`: rods, bait, echo drops, silent oil, prism powder, automaton oil, shuriken, HELM tools, and the planned ammo. Fish are not in this set, so a catch can be listed.
- `156` `reserveOf`: `AH_KEEP` of a craft ingredient (including that craft's crystals) or `wantedItem`. A farm still in progress also holds `farmGoal`.
- `190` `blocked`: currency, linkshell, busy, `NoAuction`, `aH` 0, partly charged.
- `217` `history`: last 10 rows with `buyer_name IS NOT NULL` for that item and stack flag. The `price` column of an open row is never selected. Cached 10 minutes.
- `280` `openBook`: counts of open bot rows (`sale = 0` and `buyer_name IS NULL`), grouped by seller and by item plus stack. Cached 60 seconds. A listing refreshes it first.
- `320` `feeFor`: the same base, tax, and `AH_MAX_FEE` clamp the map uses.
- `333` `quoteFor`: median of those sales. No stack history uses the single median times the stack size and logs that. No history uses `BaseSell * AH_NPC_FACTOR` times the quantity posted. Floor is `BaseSell * AH_PRICE_FLOOR_MULT` times the quantity, so a stack is not under vendor buyback. Ceiling is `BaseSell * AH_PRICE_CEILING_MULT` on the listing. If the floor is above the ceiling, the floor wins. `AH_UNDERCUT` is not applied. A real player's newest sale, if higher, is the posted price even when that is above the ceiling.
- `436` `reachable` / `451` `pickCity`: Southern San d'Oria (230), Bastok Markets (235), Windurst Woods (241), or Lower Jeuno (245), already loaded or handed to the map that runs it. The bot stays in one of those if it is already there, otherwise its nation's market, otherwise Lower Jeuno.
- `486` `findCounter`: nearest NPC whose name is Auction Counter. The hardcoded spot is that counter's position from the zone data, used until the NPC is in memory.
- `599` `emptyBox`: PostOpen, Work (so a cell left behind by a full bag is still there), Get on cells 0..7, then Recv and Get until the queue is empty or an item needs a free slot. PostClose always. Gil does not need a free slot.
- `683` `choosePost`: one full stack if the slot is a full stack and the keep count would remain, otherwise one single. Per-bot, per-item, and total caps.
- `764` `listOne`: AskCommit, then LotIn with `AucWorkIndex` 0. Success is the slot quantity dropping. The fee is the gil that actually left.
- `842` `auctionProtects`: the one outlet decision. Craft and wanted reserves stay in the bag. Other surplus is the house's when a history or a `BaseSell` floor exists and the caps have room. Callers that would vendor, bazaar, or delete must leave that stack alone.
- `861` `auctionHoldsReplaced`: `prepare` keeps a replaced piece the house can price, instead of `delItem`.
- `875` `auctionTripOpen`: `AH_TRIPS_PER_MINUTE`.
- `886` `startAuction` / `924` `onAuctionTrip`: walk, stand up, empty the box, list once, leave. A handoff uses `travel()`.
- `1017` `auctionCensus`: `bots: ah: trips N, listed N, bought N, gil out N, gil in N, fees N, failed N, open N, players online N`. `bought` stays 0. Logged on the `AH_CENSUS_MINUTES` period even when the switch is off.

### `bots.h`

- `208` `Activity::Auction`.
- `320` `AuctionTrip`.
- `416-419` `auction`, `ahRest`, `ahFeeNoted`, `ahZoneNoted`.
- `605-612` the hooks the other files call.

### `bot_ai.cpp`

- `1891` activity name `auction`.
- `1922-1926` rest `AH_TRIP_MINUTES` after a trip. `1935` clears the trip.
- `2303`, `2328`, `2357` weight `auction`, default 10, key `auction` in `ACTIVITY_WEIGHTS`.
- `3089-3096` census array includes auction, and `auctionCensus` runs on the same tick boundary. The free-bot line is `solo, farm, gather, fish, craft, seeking, bazaar, auction, idle`.
- `3127`, `3172` the roll can pick Auction. `3234` zeros the weight when the switch is off, the minute is full, the bot is resting, or the level is under `SOLO_BELOW`.
- `3796`, `3836` start and run the trip.
- `3858` eight pick attempts, one per activity.
- `5301`, `5314` a bazaar sit and an NPC sell do not interrupt an auction trip.

### `bot_shop.cpp`

- `294` NPC `keepItem` leaves a stack `auctionProtects` claimed.
- `913`, `928` with `AH_ENABLED` on, no vendor walk when nothing left is for an NPC. Off, this block is skipped.
- `997`, `1007` the bag-hold for a shop sell does the same, and an auction trip is not treated as a shop hold.
- `1127` bazaar `listsItem` returns false for a stack the house claimed. What BZ already listed stays BZ's when this is false.

### `bot_gear.cpp`

- `1120-1122` a replaced piece the house can price is not deleted.
- `1173-1181` the purge skips an auction trip, and it skips a stack `auctionProtects` claimed. Fish, craft, and gather trips were already on that list.

### `settings/bots.lua.example`

- `65` `auction = 10`.
- `76-93` phase-1 settings. `AH_ENABLED` false. `AH_SELL` true. Buy switches false and unused. No `AH_START_GIL`.

## Test plan (M1RV)

`AH_ENABLED` stays false for a first boot. After `AH_CENSUS_MINUTES` (default 10) the map log has:

`bots: ah: trips 0, listed 0, bought 0, gil out 0, gil in 0, fees 0, failed 0, open 0, players online N`

No `takes up auction` line, and no new `auction_house` row for a pool character.

Then set `AH_ENABLED = true` and restart, or reload settings if this build picks that up. Pick one online pool bot that can reach Bastok Markets, Southern San d'Oria, Windurst Woods, or Lower Jeuno.

Before:

```sql
SELECT id, itemid, stack, seller, seller_name, price, buyer_name, sale
FROM auction_house WHERE seller = <charid>;

SELECT charid, box, slot, itemid, quantity, sender
FROM delivery_box WHERE charid = <charid>;

SELECT quantity FROM char_inventory WHERE charid = <charid> AND slot = 0;
```

Give that character gil above the reserve plus the fee, and a full stack of something with `BaseSell > 0` and `aH` not 0 (a craft result or a stack of ore). Leave `AH_KEEP` of anything that craft still uses. Example, slot 0 gil and a stack in another inventory slot:

```sql
UPDATE char_inventory SET quantity = 5000 WHERE charid = <charid> AND slot = 0 AND itemId = 65535;
```

The stack has to be in the live inventory. If the bot is already online, add it the way a GM would (`!additem`) so the in-memory bag matches, or relog the bot after the SQL.

Wait for a free-bot pick (the activity gap is about 3 minutes, and only 4 trips start per minute). Expected log, in order:

- `bots: <name> takes up auction (surplus) at <Southern San d'Oria|Bastok Markets|Windurst Woods|Lower Jeuno>`
- `bots: <name> lists <stack size> <item> at <price>`
- `bots: <name> stops auction: listed`

If the stack price came from single sales, a second line says `priced <item> from single sales`. A bot under 1000 gil plus the fee, with nothing in the delivery box to collect, logs `skips the auction house: fee` once and does not list.

SQL after the list, before anyone buys:

```sql
SELECT id, itemid, stack, seller_name, price, buyer_name, sale, sell_date
FROM auction_house WHERE seller = <charid> AND buyer_name IS NULL;
```

One new row. `stack` is 1 for a full stack. `price` is the log price. `sale` is 0. `buyer_name` is null. Inventory quantity of that item dropped by the stack, and gil dropped by the fee only.

On a real client, open the auction house in any city, find that item, and buy it at or above the floor. The history packet shows the bot's name and the bid, not the floor, once the sale completes. SQL:

```sql
SELECT price, sale, buyer_name, sell_date FROM auction_house WHERE id = <listing id>;

SELECT slot, itemid, quantity, itemsubid, sender
FROM delivery_box WHERE charid = <charid> AND box = 1;
```

`buyer_name` is the player, `sale` is the bid they typed. `delivery_box` has item 65535, quantity equal to that bid, sender `AH-Jeuno`, slot at least 8 until the bot collects.

The bot's next trip (after `AH_TRIP_MINUTES`, default 30) logs:

`bots: <name> collects <bid>g from the delivery box`

Gil in inventory is the previous gil minus the fee plus the bid. That delivery row is gone. Census moves: `listed` at least 1, `gil out` includes the fee, `gil in` includes the bid, `open` drops when the row sells.

Expiry return: with `search.EXPIRE_AUCTIONS` on, set the unsold row's `date` older than `EXPIRE_DAYS` and let the search sweep run (or wait). The `auction_house` row is deleted. `delivery_box` gains the item (quantity is the stack size), sender `AH-Jeuno`, not gil. The next trip Get's it back into inventory when a slot is free. The relist, if the bot still has surplus, uses the history again and is not cheaper because the first list expired. A full bag logs `skips the auction house: no slot` and does not list on that trip.

Caps: a third open listing for one bot, or a fourth bot listing of the same item and stack flag, or 400 open bot rows, logs `skips the auction house: cap` and still collects.

A nation city that this process cannot load and cannot hand off logs `skips the auction house: zone` once.

## Assumptions

- Floor, no-history price, and the single-to-stack crossover are per unit times the quantity posted. The ceiling in the design is `BaseSell * AH_PRICE_CEILING_MULT` on the listing, not times the stack size. A floor above that ceiling wins, so a stack is never under what a vendor pays for the whole stack.
- `AH_UNDERCUT` is shipped at 0 and phase 1 does not apply it, even if the setting is later raised.
- No starting gil. A bot that cannot pay the fee and still hold `AH_FEE_RESERVE` does not list. That line is logged once until a later check shows the gil is enough.
- Crystals of the bot's own craft are kept up to `AH_KEEP` and the surplus can be listed. Crystals are not a blanket exclusion.
- Open asking prices are not read. Cap checks count open rows. They do not look at `price` where `buyer_name` is null.
- `AucWorkIndex` 0 is accepted on LotIn. The server range-checks it and does not use it for the listing slot.
- PostOpen, Work, Recv, Get, and PostClose run in one think because `dispatch` finishes each handler before `send` returns. Work is included so an item already sitting in a cell (a previous Get that found no slot) is still collected. At most 128 queued rows are pulled per trip.
- A map handoff does not carry the in-memory trip. `travel()` saves the counter position. The other process logs the bot in there, and a later auction roll finishes the visit.
- Sale history is cached for 10 minutes and shared by every bot, so a tick does not repeat the query. The open-listing counts are cached for 60 seconds and forced fresh when a trip is about to list.
- Once a farm ends, `farmGoal` is cleared with the activity. The reserve after that is `AH_KEEP` for craft materials and `wantedItem`, not the old 6..12 goal.
- When the caps are full, ordinary surplus is not held for the house: the bazaar keeps what it already lists, and an NPC can sell the rest. Craft and wanted reserves are still not purged or vendored while `AH_SELL` is on. During the walk itself the purge does not run.
- Buy settings are in the example and left false. This phase sends no Bid. `bought` on the census stays 0 so phase 2 can fill it.
- Replaced gear is held when the house can price it, even if the caps are full, because `delItem` would not come back. Equipped gear is not listed.
- The four counters are the first Auction Counter in each of those zone files (Southern San d'Oria, Bastok Markets, Windurst Woods, Lower Jeuno). Adoulin and Whitegate are not used.
