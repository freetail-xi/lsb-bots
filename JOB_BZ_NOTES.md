# Job BZ notes

Phase 1 only: a free bot that finished a fish, craft, or gather trip can sit a Jeuno bazaar. `BAZAAR` defaults to false. With it off, the new branches return before they send a packet, change a weight, or skip a purge. No auction-house listing, farm party, lot, or NM.

This workspace has no map build, so these changes were not compiled here. M1RV is the first compile and the in-game check.

## Changes

### `bots.h`

- `207` — `Activity::Bazaar` appended after `Seeking`, so the census indexes for the older activities stay put.
- `297` — `BazaarTrip`: walk, comment, price menu, one slot per tick, publish, then sit. `watched` is the slot, item, quantity, and price seen when the icon went up.
- `399`–`405` — `bazaar` trip, `bazaarOffer`, `bazaarRicher`, `bazaarSat`, `bazaarKind` (1 Port Jeuno fish, 2 Upper Jeuno craft, 3 Upper Jeuno gather), `bazaarRest`, `bazaarQuote` (item to price, filled once per offer).
- `577`–`589` — bazaar entry points used from the AI, the logout module, and the bag purge.

### `bot_ai.cpp`

- `1890` — activity name `bazaar`.
- `1904`–`1931` — stopping a bazaar logs `bots: <name> closes the bazaar: <reason>`, drops the spot hold, and on `sold out` or `nothing to sell` clears the offer. On `time` it sets `bazaarSat` and a 3-minute rest. A fish, craft, or gather stop calls `noteBazaarStock`. The existing `bots: <name> stops bazaar: <reason>` line still follows.
- `2295`, `2320`, `2348` — `ACTIVITY_WEIGHTS` built-in and settings key `bazaar`, default 10.
- `3080`–`3087` — census array is 8 wide. The line is `bots: free bots: solo {}, farm {}, gather {}, fish {}, craft {}, seeking {}, bazaar {}, idle {}`.
- `3116`, `3123`–`3156`, `3212`–`3214` — picker rolls bazaar after craft and before seeking, and only while `BAZAAR` is on and the last trip left a quotable item. The name-hash +10 still uses the original six slots.
- `3772`, `3806`–`3810`, `3828` — start and tick the sit. The picker tries 7 activities.
- `4193` — `travel` waits when this character still has a price and the destination is another zone.
- `4428`–`4439` — the next think sends the clear packets, then calls `travel` again.
- `4726`–`4729` — a party invite while the price menu is open sends 0x109 and returns. The next tick stops the sit and accepts.
- `5271`–`5281` — a nearly full bag of stock that prices above `BaseSell`, and that has not already had its timed sit, starts a bazaar before the NPC sell.

### `bot_shop.cpp`

- `903`, `923` — NPC sell leaves the stock alone when a bazaar pays more and Jeuno is loaded, and after a timed sit so the gap does not vendor it. A roomy bag never reaches this check.
- `1005`–`1028` — Port Jeuno row and Upper Jeuno row, plus the zoneline points used as a 12-yalm keep-out.
- `1070`–`1104` — what may be priced. See Assumptions for the keep list.
- `1113`–`1259` — median of the last 10 `auction_house.sale > 0` rows, else `BaseSell * BAZAAR_MARKUP`, floored at `BaseSell`, capped at `40 * BaseSell` and 99,999,999. Same-zone undercut is one scan when the price phase starts.
- `1357`–`1390` — 0xDE comment, 0x10B with `AllListClearFlg` 0, 0x10A per slot, 0x109.
- `1467`–`1541` — a sale is a drop in stack quantity plus a rise in gil. One slot uses the gil delta. Several slots in one tick split that delta by price times count.
- `1556` — `bots.BAZAAR`, default false.
- `1571` — at the end of a fish, craft, or gather trip, quote each listable item once and remember whether any price is above `BaseSell`.
- `1617` — purge skip: a priced stack, or listable stock while an offer or a sit is active.
- `1639`, `1649` — full-bag preempt, and the sit itself. Walk cap is 30 minutes. The 120-minute timer starts when 0x109 is sent.
- `1756` — `bots: <name> bazaar spot <zone> (x, y, z)` once the bot is standing on the chosen point.
- `1848` — `bots: <name> opens a bazaar at <zone> (<n> items)`. `<n>` is priced slots.
- `1518` — `bots: <name> sells <n> <item> by bazaar to <buyer> for <gil>g`.
- `1894` — sitting means phase sit or later and `hasBazaar()`.
- `1908`, `1948`, `1974` — leaving the zone for good sends 0x10B, 0x10A price 0 on every priced slot, 0x109, and logs `bots: <name> closes the bazaar: leaving`. `gPriced` is empty unless a sit wrote a price, so a server that never turned `BAZAAR` on does not wait in `travel`.

### `bot_module.cpp`

- `2281`, `2484`, `2531` — rotate selection, rotate logout, and `canEndSession` skip a bot who is sitting with a price set. `LogoutWhy::Empty` is unchanged and still logs them out.

### `bot_gear.cpp`

- `1171`, `1179` — the bag purge skips a stack `bazaarProtects` claims. With `BAZAAR` off that function returns false, so the purge list is the old one.

### `settings/bots.lua.example`

- `64` — `bazaar = 10` inside `ACTIVITY_WEIGHTS`.
- `68`–`71` — `BAZAAR = false`, `BAZAAR_MARKUP = 4`, `BAZAAR_SIT_MINUTES = 120`, `BAZAAR_MESSAGE = "Selling."`.

## Test plan for M1RV

Copy the four keys into the live `settings/bots.lua` and set `BAZAAR = true`. Leave it false on a server that should not change. Rebuild the map.

1. A free bot finishes a fish trip with a sellable catch, or a craft or gather trip with a sellable yield. Map log, in order:
   - `bots: <name> takes up bazaar (fish|craft|gather) at <Port Jeuno|Upper Jeuno>`
   - `bots: <name> bazaar spot <zone> (x, y, z)` — stand on that point in game and confirm it is floor, 8 or more yalms from every NPC, and clear of the zoneline.
   - `bots: <name> opens a bazaar at <zone> (<n> items)`
   - Census, when it next prints: `bazaar` is greater than 0 while they sit.
2. On a real player in that same zone, target the bot, open the bazaar, and buy one stack (or one piece). The comment is `Selling.` The map log is `bots: <name> sells <n> <item> by bazaar to <player> for <gil>g`. The gil in the log matches the price times the quantity. Tax in Jeuno is 0, so the buyer pays the listed price and the seller receives that amount.
3. SQL, seller character id in place of `?`. Gil is slot 0, item 65535, `quantity`. A listed slot has `bazaar` equal to the per-piece price. After the buy, that slot's `quantity` dropped by the amount bought, or the row is gone if the stack sold out, and slot 0 `quantity` rose by the logged gil.

```sql
SELECT slot, itemId, quantity, bazaar
FROM char_inventory
WHERE charid = ? AND location = 0 AND (slot = 0 OR bazaar > 0)
ORDER BY slot;

SELECT bazaar_message FROM char_stats WHERE charid = ?;
```

4. Wait out `BAZAAR_SIT_MINUTES`, or buy until nothing priced remains. Log: `bots: <name> closes the bazaar: time` or `sold out`, then `bots: <name> stops bazaar: ...`. On `time`, `bazaar` on the remaining stacks stays set and the icon stays up while the bot is still in the zone. On `sold out`, no inventory row still has `bazaar > 0`.
5. Send the bot to another zone (a new fish or craft trip is enough). Before the zone change: `bots: <name> closes the bazaar: leaving`. After the zone-in, `bazaar` is 0 on every inventory row.
6. With `BAZAAR` false, a finished trip does not log a bazaar line, the census has no `bazaar` count above the idle wording change (the word is in the format string; the count stays 0), and NPC sell plus the bag purge behave as they did before this job.

## Assumptions

- Upper Jeuno's design point `(10, -3, -55)` is about 5 yalms from the Lower Jeuno zoneline at `(4.763, -1.796, -54.883)`. The row used is `(18, -3, -62)` through `(33, -3, -62)`, step 3 on x. Port Jeuno starts at `(-80, 8, -20)` and steps about 3 yalms southwest, away from Gekko at `(-66.816, 7.979, -5.427)`. Measured against the zone NPC and zoneline yaml; the closest Port NPC on that row is Silent Lynx at about 9.4 yalms, and the Upper row is more than 12 yalms from the guide stone, Home Point #2, and Zekobi-Morokobi. These tiles still need an in-game navmesh check. The spot log is the check. At runtime a point within 8 yalms of an NPC, 12 of a zoneline, or 2.5 of another character is skipped and the next index is tried. Arrival radius is 1.5 so a neighbor 3 yalms away is not "arrived".
- `bazaar = 10` is the weight this job adds. The spec said to add the key and did not give a number.
- The history query is `SELECT sale FROM auction_house WHERE itemid = ? AND sale > 0 ORDER BY sell_date DESC LIMIT 10`. It does not split by stack, and there is no override table. The undercut reads `getCharPrice()` on characters in the same zone, once, when pricing starts. The floor is `CItem::getBasePrice()` (`item_basic.BaseSell`). `priceOf()` returns `0xFFFFFFFF` when `BaseSell` is 0, so it is not the floor.
- "Worth more listed" means the quote is strictly above `BaseSell`. A median under the floor is clamped to the floor and is not worth more, so the NPC sell can still run. Fish stay out of that NPC sell because `tradeKept` already holds them.
- Listable: the trip's yield, including fish, and including Rare and NoSale, because the bazaar handler prices those. Unlisted: Ex, currency, every equipment, weapon, and linkshell (worn or not), echo drops 4151, silent oil 4165, prism powder 4164, automaton oil 18731, shihei, the bot's ammo, rods, bait, sickle 1020, hatchet 1021, pickaxe 605, the bot's own craft materials, and the current wanted or farm item. A busy item is skipped unless it is already priced.
- Pricing does not consume a slot, so a bag with fewer than 3 free slots is still listed. The sale is what frees a slot. The design's "3 free slots left after the listing" is the later farm-party stop; phase 1's full bag is the case that bazaars instead of walking to an NPC.
- After a timed sit, `bazaarSat` stops the full bag from forcing another sit. The picker may roll bazaar again. The NPC sell stays off for that richer stock during the gap. A new fish, craft, or gather trip clears `bazaarSat`.
- If the Jeuno zone is not loaded, the first full bag falls through to the NPC sell. After a sit has happened, that stock is not vendored.
- `BAZAAR_SIT_MINUTES` of 0 is treated as 120. The sit timer starts at 0x109. The walk gives up at 30 minutes (`too long`).
- The buyer name is the single customer, or the single real player in the zone who now holds the item. Otherwise the log says `a buyer`.
- A death homepoint is a menu packet, not `travel`, so prices stay until the next `travel` into another zone. Session logout and rotate skip a sitter. Over-cap logout does not. Empty-server drain does not.
- Turning `BAZAAR` off ends the sit on the next tick. Prices already written stay until the next `travel` to another zone, which still clears them because the character is in the priced set.
- The open log counts priced slots. The sale log counts pieces.
