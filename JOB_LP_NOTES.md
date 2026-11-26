# JOB_LP notes

`bots.LOOT_PASS` (default false). While it is on, a bot that shares a treasure pool with a real player sends one pass per tick for one slot it has not answered. It never lots from this path. `settings/bots.lua` was not changed. The server source was not changed.

## What changed

- `settings/bots.lua.example:122` — `LOOT_PASS = false`, next to `INTERACTIONS`, read with `settingOr` as `bots.LOOT_PASS`.
- `bot_ai.cpp:4305-4349` — `passLoot`, beside `passForPlayer` (`bot_ai.cpp:4270-4303`, body unchanged). One `GP_CLI_COMMAND_TROPHY_ABSENCE` (`0x042`) via `makePacket` + `send`, then return. No `0x041`.
- `bot_ai.cpp:5710-5719` — same call site as `passForPlayer`, still before `egAct` / `lotPool`. The key on calls `passLoot`. The key off calls `passForPlayer`.
- `bot_ai.cpp:3258-3281` — census count. `bot_ai.cpp:3293` (`noteCensus`, with the other census calls) and `bot_ai.cpp:5113` (`think`, because a bot in a party is not a free bot and never reaches `noteCensus`). Every ten minutes while the key is on: `bots: loot pass: <count>`. The count is passes the server recorded, not refused retries.
- Log, once the pass is on the slot (or the slot was cleared because that pass resolved it): `bots: <bot> passes <item> for <player>`. `<player>` is the first real member of `getMembers()`, and only that character's name. A refused pass (slot unchanged, bot still absent from `Lotters`) is not logged and is retried next tick.

`lotPool` in `bot_eg.cpp` is unchanged. It still runs after this pass. A slot already in `Lotters` is skipped, so a pass here and a later `lotPool` pass do not answer the same slot, and this path never turns a lot into a pass.

## Real player in the pool

The bot's pool is `CCharEntity::PTreasurePool` (`char_entity.h:555`). Members are `CTreasurePool::m_Members`, returned by `getMembers()` (`treasure_pool.h:91`, `treasure_pool.cpp:66-68`). That list is the definition of who shares the drop.

`CParty::ReloadTreasurePool` (`party.cpp:977`) puts a character on another member's pool only when that member is in the same zone. Alliance: `party.cpp:1001`. Party with no alliance: `party.cpp:1021`. A zone-wide pool instead adds whoever zones in (`zone.cpp:1166-1170`).

A member counts as a real player when `objtype == TYPE_PC` and `!isPoolChar(id)`. `isPoolChar` (`bot_pool.cpp:657-659`) is the same bot check `passForPlayer` (`bot_ai.cpp:4279`) and `realCompany` / `lotPool` (`bot_eg.cpp:207-209`) already use. No zone scan. If every member is a bot, `passLoot` sends nothing.

## Already answered

Same test as `lotPool` (`bot_eg.cpp:1034`): skip the slot when `hasLottedItem` or `hasPassedItem` is true.

- `hasLottedItem` (`treasure_pool.cpp:432-444`) is true when this character's id is already in that slot's `Lotters`.
- `hasPassedItem` (`treasure_pool.cpp:446-462`) is true when that `Lotters` entry has `lot == 0`.
- A lot appends a `LotInfo` (`treasure_pool.cpp:341-345`). A pass does too, with `lot` 0 (`treasure_pool.cpp:385-403`). Both mean the bot has answered, so this path will not send again and will not overwrite a lot with a pass.

The client packet is still refused in a cutscene (`0x042_trophy_absence.cpp:31`, `BlockedState::InEvent`). `passLoot` also returns while `isInEvent()`. **Reviewer change (laptop):** it does NOT skip a dead bot, unlike `passForPlayer`. The server takes a pass from a dead member (0x042 only blocks InEvent), and a dead bot that never passes stays in the 5-minute random set.

A bot that has passed is not in the 5-minute random set. That set is members who have a free inventory slot and have not passed (`treasure_pool.cpp:524-548`). The pool lifetime is 5 minutes (`treasure_pool.cpp:36`).

## Key off

`passLoot` is not called. `passForPlayer` keeps its current conditions: `INTERACTIONS` on, a real player in the bot's own party, a pool, not in an event, not dead. An alliance mate in another party still does not start it. `lotPool` is unchanged. The census prints nothing and does not count.

## Test plan (M1RV)

Turn `bots.LOOT_PASS` on in the test server's `settings/bots.lua` only. Leave the example default false.

1. Allied, same zone. A real player and a bot party, allied, in Ru'Aun (or any zone where `ReloadTreasurePool` has put them on one pool). Kill one mob.
2. Every bot passes. One log line per bot per drop, `bots: <bot> passes <item> for <player>`, and no second line for that same slot. No lot from this path.
3. The player's lot wins. Lot on the player. The item goes to the player, not to a bot.
4. An unwanted drop is not handed to a bot at 5 minutes. Kill another mob. Do not lot and do not pass on the player. Confirm every bot logged a pass. Wait out the 5 minutes. The item must not be on a bot. The player, who has not passed, is still a candidate; a bot that passed is not (`treasure_pool.cpp:535`).
5. An Exclusive item and a coin, on a later kill, use the same pass and the same log.
6. Key off. Set `LOOT_PASS` false and restart the setting. Allied bots in the other party do not pass. With `INTERACTIONS` on and the player in the bot's own party, the old line is back: `bots: <bot> passes loot with <player>`. An EG farm party with a real player in the alliance still passes only through `lotPool`, one slot a tick, and still does not lot.
