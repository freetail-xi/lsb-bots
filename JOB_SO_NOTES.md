# Job SO notes

Worktree only. Not compiled. The game client was not launched. `settings/bots.lua` was not edited. Nothing was committed. The server tree (`/home/cocien/src/server-grokbuild`, and the same handler in `/home/cocien/src/server-ref`) was read and not changed.

## Cause

`sortBags` sent `GP_CLI_COMMAND_ITEM_STACK` (0x03A) and the map thread ran the player's sort handler to the end. That handler is a nested walk of one container (`src/map/packets/c2s/0x03a_item_stack.cpp:55-111`). Each pair that can merge starts its own `ItemClaimTransaction` (`0x03a_item_stack.cpp:96-109`). `moveBetween` (`src/map/items/transactions/item_claim.cpp:97-105`) takes from the later slot and merges into the earlier one, and each of those calls `applyItemUpdate` immediately. A quantity change is one `UPDATE char_inventory` (`src/map/items/transaction.cpp:116-122`) plus an item-quantity packet (`transaction.cpp:130`). A stack that hits zero is one `DELETE FROM char_inventory` (`transaction.cpp:134-138`) plus an empty-slot packet (`transaction.cpp:146`). There is no `charutils::SaveCharInventory`. The per-slot write is this `UpdateItem` path, one round trip per changed slot, two per merged pair, all on the logic thread.

The nested walk is not the spike: an inventory is at most 80 slots. The bot only ever sorted the inventory, so it was not a scan of every bag. The packets are a queue push. The 211–248 ms lines are the round trips. A bag of loose crystals is a few dozen merges, and that is a quarter of a second.

The old caller made that worse. It waited three minutes, then sorted the whole bag in that one handler, and allowed only one bot on the server to do it every three seconds.

## Fix

`sortBags` (`bot_gear.cpp:2388`) no longer sends 0x03A. It merges with the handler's rules: an earlier partial stack absorbs a later partial stack of the same id, a full stack is left alone, and a busy slot (equipped, bazaar, or already claimed) stays where it is. Quantities are applied in a local table first (`bot_gear.cpp:2434-2465`). One pass writes at most eight merges (`kSortMoves`, `bot_gear.cpp:74`). The rest wait for the next upkeep pass (`bot_gear.cpp:2456-2459`, `2608-2613`).

The database write is one transaction (`bot_gear.cpp:2529-2552`): one bulk `UPDATE` for the new quantities and one bulk `DELETE` for slots that hit zero. `executeBulk` sends every row of a statement in one round trip. Memory is updated only after that commit (`bot_gear.cpp:2581-2604`), with the same quantity packet, empty-slot packet, `OnItemDrop`, and equip resync the handler uses, then one `ITEM_SAME`. Currency at quantity zero stays in the slot, as `UpdateItem` does.

It runs only when the inventory changed. `inventoryStamp` (`bot_gear.cpp:1359`) mixes each inventory slot's id, quantity, and busy flag. `gearStamp` (`bot_gear.cpp:1311`) leaves quantity out, so a crystal pulled off a second stack would not show up there. After a pass that has nothing left to merge, the stamp is stored on the bot (`bots.h:2027-2028`). The stamp is computed at `bot_gear.cpp:2402` and the next routine returns at `bot_gear.cpp:2403-2406` until the bag changes. A pass that stopped at eight merges leaves the stamp clear so the next pass continues. A failed write does not touch the bag. It waits ten seconds, then twenty, then forty (`bot_gear.cpp:2568-2577`). The fourth failure stores the stamp (`bot_gear.cpp:2557-2565`) and waits until the bag changes.

Upkeep still calls it from `bot_module.cpp:1840`, once every two seconds, spread by character id (`bot_module.cpp:1583-1584`).

The result matches a player sort of the inventory. Items move only by quantity. A stack that is emptied is removed. Nothing is created, and a busy piece is not combined.

## Expected cost

An unchanged bag is one walk of the inventory (at most 80 slots) and no SQL.

A changed bag is one transaction: `BEGIN`, one bulk update, one bulk delete, `COMMIT`. That is a handful of milliseconds for up to eight merges, where the old path spent two round trips on every merge and 211–248 ms on a full bag. A bag that needs forty merges finishes over five routine passes, about ten seconds, each pass the same small transaction, instead of one quarter-second spike.

At most four of those transactions commit on one logic tick (`kSortPerTick`, `bot_gear.cpp:75`; `sortWriteAllowed`, `bot_gear.cpp:1691`). A bot past that is left unsorted. Its stamp stays stale, so a later routine pass tries it, and a bag that did not change does not spend the budget.

## Review fixes

- bot_gear.cpp sort budget: fixed. One logic tick commits at most four inventory sorts. `sortWriteAllowed` (`bot_gear.cpp:1691`) is a counter reset when the tick changes, and a bot past it returns with the stamp left stale so the next routine pass tries it (`bot_gear.cpp:2521-2527`).
- bot_gear.cpp failed sort retry: fixed. The wait is 10s, then 20s, then 40s (`bot_gear.cpp:2568-2577`). The fourth failure stores the stamp and clears the wait (`bot_gear.cpp:2557-2565`, `sortFails` at `bots.h:2029`), so the routine returns until the bag changes and the count starts over.
- JOB_SO_NOTES.md line numbers: fixed. `gearStamp` is `bot_gear.cpp:1311`. The inventory stamp is computed at `bot_gear.cpp:2402` and the early return is `bot_gear.cpp:2403-2406`.
