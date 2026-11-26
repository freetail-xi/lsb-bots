# JOB_LL notes

`bots.LOOT_AFTER_PASS` (default false). It does nothing unless `bots.LOOT_PASS` is also on. While both are on, a bot that shares a treasure pool with a real player may lot one slot a tick, and only after every real player in that pool has passed the slot. Otherwise it still passes, one slot a tick, as LP does. `settings/bots.lua` was not changed. The server source was not changed.

## What changed

- `settings/bots.lua.example:123` — `LOOT_AFTER_PASS = false`, the line after `LOOT_PASS`, read with `settingOr` as `bots.LOOT_AFTER_PASS`.
- `bot_ai.cpp:3260-3285` — census. The LP line is now `bots: loot pass: <passes>, lots <lots>`. `gLootLots` counts lots the server recorded, the same way `gLootPasses` counts passes. With `LOOT_PASS` off both counters are cleared and the line is not printed. Party bots still hit this from `think` (`bot_ai.cpp:5284`), free bots from `noteCensus` (`bot_ai.cpp:3298`).
- `bot_ai.cpp:4310-4432` — helpers beside `passLoot`: `wantsDrop`, `canHoldDrop`, `realAnswer`, `lowestLotter`.
- `bot_ai.cpp:4437-4444` — `setLootBots` / `clearLootBots`. `bot_module.cpp:800` points them at `online_` for the think loop. `bot_module.cpp:940` clears the pointer before any bot is erased. `passLoot` only reads that list to pick one lotter.
- `bot_ai.cpp:4450-4519` — `passLoot`. With the new key off, the slot loop is the LP pass (`GP_CLI_COMMAND_TROPHY_ABSENCE`, `0x042`). With it on, a slot every real player has passed may send `GP_CLI_COMMAND_TROPHY_ENTRY` (`0x041`) instead. Still one packet, then return. Still nothing while `isInEvent()`.
- `bot_ai.cpp:5883-5890` — same call site as LP. `LOOT_PASS` off still calls `passForPlayer` and never enters `passLoot`.
- `bot_eg.cpp:45-62` — `canSellItem` / `canSellId` moved out of the anonymous namespace so `passLoot` can call `canSellId`. The sell rule is unchanged. `lotPool` is unchanged.

Lot log, once the lot is on the slot (or the slot was cleared because that lot resolved it): `bots: <bot> lots <item> after <player> passed`. `<player>` is the first real member of `getMembers()`, and only that character's name. A refused lot (slot unchanged, bot still absent from `Lotters`) is not logged and is retried next tick. A pass uses the LP line and increments the pass count, not the lot count.

## Every real player passed

The real-player test is the one `passLoot` already used (`bot_ai.cpp:4461-4464`): `objtype == TYPE_PC` and `!isPoolChar(id)`. `isPoolChar` is `bot_pool.cpp:657-659`. Members are `CTreasurePool::getMembers()` (`treasure_pool.h:91`, `treasure_pool.cpp:66-68`).

`realAnswer` (`bot_ai.cpp:4370-4396`) walks those real members for the slot:

- Not in `Lotters` at all (`hasLottedItem` false, `treasure_pool.cpp:432-444`): they have not answered. The slot is a wait. `passLoot` sends nothing for it and goes to the next unanswered slot (`bot_ai.cpp:4484-4487`).
- In `Lotters` with `lot != 0` (`hasPassedItem` false, `treasure_pool.cpp:446-462`): they lotted. Once every real member has answered, the bot passes. It does not lot a slot a real player has lotted.
- Every real member is in `Lotters` with `lot == 0`: they have all passed. Only then may this bot lot.

A slot a real player has not answered stays unanswered by this bot, so the bot is still in the 5-minute random set for that slot (`treasure_pool.cpp:524-548`) until it later passes or lots. The wait is there so the bot does not lot against someone who has not decided. A player who never answers can still leave the bot in that set until the pool expires.

## Useful to the bot

`wantsDrop` (`bot_ai.cpp:4332-4352`) is true when any existing helper already wants the item. If none of them match, the bot passes.

- `Bot::wantedItem` (`bots.h:483`) equals the drop.
- `Bot::farmItem` equals the drop and `farmGoal > 0` (`bots.h:485-486`). Joining a party clears both (`stopActivity`, `bot_ai.cpp:2016-2017`), so a bot already in the party usually misses this one. `wantedItem` is left set.
- `ownsCraftMaterial` (`bot_trade.cpp:2018`): an ingredient or crystal of this bot's own craft.
- A live `CRAFT_SUPPLY` plan: `bots.CRAFT_SUPPLY` on, `supply.item` is the drop, `supply.source` is not 0 and not `kSupplyNone`, and `supply.until` is still in the future (`bots.h:345-356`). A give-up and an expired plan do not count. The field is not read while `CRAFT_SUPPLY` is off.
- `canSellId` (`bot_eg.cpp:59-62`, rule at `bot_eg.cpp:45-57`): a bazaar can list it. Currency, equipment, weapons, linkshells, Rare, Exclusive, echo drops, silent oil, and prism powder are not.

`canHoldDrop` (`bot_ai.cpp:4356-4367`) is the two refusals in `CTreasurePool::lotItem` (`treasure_pool.cpp:329-338`). No free inventory slot (`freeSlots` <= 0, `bot_ai.cpp:1954`), or the item is `xi::ItemFlag::Rare` and `charutils::HasItem` is already true. A missing item row cannot be held, so the bot passes. Both have to be true, along with `wantsDrop`, or the bot passes.

## One bot per slot

`lowestLotter` (`bot_ai.cpp:4401-4432`) is the lowest char id among pool bots (`TYPE_PC` and `isPoolChar`) that `wantsDrop` and `canHoldDrop`. That bot lots. The others pass.

A bot that wants the drop but cannot hold it is not in that set. `lotItem` would refuse the packet, and treating it as the lotter would make every other bot pass and leave the drop with nobody. The server still awards the highest lot if more than one bot lots (`treasure_pool.cpp:347-357`). This only stops the rest from lotting the same junk.

The online list is the one `setLootBots` stored for this tick. A pool bot that is not on it is skipped. If the list is missing, nobody is elected and this bot passes.

`0x041` is `GP_CLI_COMMAND_TROPHY_ENTRY` (`bot_ai.cpp:4491-4494`), `TrophyItemIndex` set, `PropertyItemIndex` 0, through `makePacket` and `send`. The handler lots 1 to 999 (`0x041_trophy_entry.cpp:36-41`) and refuses the packet in an event (`0x041_trophy_entry.cpp:31`). Dead is still allowed, same as a pass: both packets only block `InEvent`.

`lotPool` (`bot_eg.cpp`) is unchanged and still runs after this (`bot_ai.cpp:5891`). On an EG farm bot with a real player in the party or alliance, `lotPool` passes the first unanswered slot. A slot `passLoot` left waiting can be passed by `lotPool` on the same tick, so that bot will not be waiting to lot it later. The M1RV lot case is a normal allied party, not an EG farm party.

## Key off

`LOOT_AFTER_PASS` off: `passLoot` does not read the new helpers. Every unanswered slot is a pass, one a tick, as LP left it. The census still prints while `LOOT_PASS` is on, with `lots` at 0.

`LOOT_PASS` off: `passLoot` is not called. `passForPlayer` keeps its own conditions. Nothing in this job runs. The census prints nothing.

## Test plan (M1RV)

Turn `bots.LOOT_PASS` and `bots.LOOT_AFTER_PASS` on in the test server's `settings/bots.lua` only. Leave the example defaults false. Use a normal bot party allied to the player, same zone, not an EG farm party.

1. Kill one mob. Do not lot and do not pass on the player. No bot logs a pass or a lot for that slot while the player has not answered. No `0x041` and no `0x042` for it.
2. Lot on the player. Each bot then logs `bots: <bot> passes <item> for <player>`, once. None logs `lots`. The item goes to the player.
3. Kill another mob that drops something `canSellId` would list (not gear, not Rare, not a medicine). Pass on the player. One bot, the lowest char id that has a free inventory slot, logs `bots: <bot> lots <item> after <player> passed`. The other bots log a pass for that item, not a second lots line. The item is on the lotting bot.
4. A piece of gear no bot has as `wantedItem`, a craft material, or a supply item: every bot passes. No lots line. It is not on a bot at 5 minutes.
5. A Rare the elected bot already holds, or a bot with a full inventory: that bot passes. Another bot that wants it and can hold it may lot. If none can, every bot passes and the drop is not given to a bot.
6. Put the elected bot in a cutscene before it answers. It sends nothing until the event ends. It does not lot during the event.
7. `LOOT_AFTER_PASS` off, `LOOT_PASS` still on. Allied bots pass every slot, one a tick, and never log `lots`. The census line shows `lots 0`.
8. Both off. Allied bots in the other party do not pass. With `INTERACTIONS` on and the player in the bot's own party, the old line is back: `bots: <bot> passes loot with <player>`.

## Reviewer change (laptop, 2026-11-26)

While a real player has not answered a slot, the bot used to wait with no limit. A bot that has not passed stays in the 5-minute random-award set (`treasure_pool.cpp` 524-548), so a player who walked away could lose the drop to a bot. Now the wait ends when the drop is 4 minutes old (`TreasurePoolItem::TimeStamp`, `treasure_pool.h` 63; lifetime `treasure_livetime` 5min, `treasure_pool.cpp` 36), and the bot passes.
