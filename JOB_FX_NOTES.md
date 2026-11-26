# Job FX notes

Four bugs from the M1RV test. This tree cannot compile the module; each call was checked against the server headers.

## 1. Party leader logged as "?"

`GetLeader()` is null when the leader is not in this process's member list. `RefreshFlags` and `PopMember` clear `m_PLeader` once that character zones off the map. The join line used `PLead != nullptr ? PLead->getName() : "?"`, so the log was `bots: Alus joins ?'s party`. An empty name would have printed `joins 's party`, not the question mark.

`bot_ai.cpp:3915` `partyLeaderName` uses the loaded leader when that name is non-empty. Otherwise it reads `chars.charname` for the row in `accounts_parties` with `partyflag & PARTY_LEADER` (the same flag `CParty::RemovePartyLeader` already queries). The join log (`bot_ai.cpp:4719`) and the out-of-band leave log (`bot_ai.cpp:4785`) print `Name's party` when that returns a name, and `party <id>` when it does not. `notedParty` still limits the join query to once per party.

## 2. Gathering left a trade or event open

`bot_trade.cpp` already closes fishing on every stop: `stopFishing` calls `releaseLine`, which sends the client's end packet (`RequestEndMiniGame`, then `RequestRelease`). Gathering is the same kind of trip, but it lives in `bot_ai.cpp`. `stopGather` only cleared `bot.gather`. Timeouts (`no event`, `5 minutes`), errors (resting, point gone, no tool, bag, attacked, joined a party), and death when `waiting` was already false never sent `0x05B`.

HELM `onTrade` calls `tradeComplete()` only when the tool breaks. Otherwise `GP_CLI_COMMAND_ITEM_TRANSFER` ends in `releaseUnconfirmed()`, which keeps the `NpcTradeTransaction`. If the point has a cutscene, the script starts it and the yield is already in the bag. The client closes that with `GP_CLI_COMMAND_EVENTEND` (`0x05B`). `OnEventFinish` and `endCurrentEvent` then remove the transaction and `TradeContainer->Clean()`. There is no client packet that cancels an NPC offer that never opened a cutscene (`0x033` is a player trade).

`bot_ai.cpp:1956` `closeGatherHold` sends `0x05B` through the existing `finishEvent` when a non-entry event is open and the character is still in the zone. If no event remains and an `NpcTradeTransaction` is still open, it removes that transaction and cleans the container, which is what the event-end handler does. `stopGather` (`bot_ai.cpp:1980`) calls this before dropping the trip, so every exit that already called `stopGather` closes the hold, including the timeouts. Zoning still sends nothing: `closeGatherHold` returns when `loc.zone` is null or status is `Disappear`. The battlefield entry menu (`kEntryEvent`, 32000) is left alone. A bazaar-hold return sits above the event handler; a gather cutscene that is still waiting is finished there so it cannot sit open. Death closes the hold even when `waiting` is already false.

## 3. Level-up congrats and close-range say never logged

`isCongrats` already matches `gz` as a whole word, case-insensitive, through `saysPhrase`. `saysQuiet` does not match it. The order parser does not run for `/say`. An unnamed `/say` from a real player reaches `respond`: a citizen within 6 yalms still answers first (that is the CH rule, and it is a city check, not the dunes), then congratulations, then the unnamed close-range branch. Those two checks were reached. Both failed their conditions.

The cheer only watched `GetMLevel()`. `AddExperiencePoints` always increments `jobs.job` and still sends the level-up message when `m_LevelRestriction` skips `SetMLevel`. A synced party dings on the job level while `GetMLevel` stays flat, so `leveledAt` was never set and `congratulate` returned before the debug line. `prepare` diaries `reached level` from `GetMLevel` and did not set `leveledAt` either.

`bot_module.cpp:904` stores and compares `jobs.job[main job]`. The first read is still not a ding. A job change still only updates `levelSeen`. A rise on the same job sets `leveledAt`. `bot_gear.cpp:1054` sets `leveledAt` on that same diary path when the main job has not just changed, so a rise `prepare` records is a cheer too. The prompt's level is `levelSeen` (the job level), not the synced `GetMLevel`.

`distance()` is 3D. `CHAR_INRANGE` is 50 yalms in 3D, so a `/say` still arrives, but `kCloseSay` is 6. On a dune the vertical gap alone is enough to fail "standing next to the party", and the close-range line never logged. `hearsLevel` (`bot_chat.cpp:1398`), the close-range scan (`bot_chat.cpp:1534`), and the nearer-player check (`bot_chat.cpp:1580`) now pass `ignoreVertical`. The citizen 6-yalm check is unchanged.

## 4. One-item NPC sell repeated

`shopSellIfNeeded` started a trip whenever free slots were under 5. A bag that is mostly kept stacks (crystals, seals, `keepItem`) and one sellable stack either sold and the next drop started another trip, or the trip ended at 5 free slots without `shopNoSell`. `shopNoSell` is only set when nothing left to sell still leaves the bag under 5, so it did not stop the one-item loop.

`bot_shop.cpp:913` counts stacks `keepItem` would not keep. Each one frees one slot. A trip starts only when that count is at least 3, or the bag has no free slot and the trip frees any slot at all (`bot_shop.cpp:968`). Otherwise `shopSellAfter` is set 30 minutes ahead and the skip is logged once per window. A later tick that becomes worth a trip does not wait out the rest of that window. `shopNoSell` is not used for the backoff, so `shopHoldsLoot` still holds the purge while the bag is under 5 free slots.

## Assumptions

- The leader row is `accounts_parties.partyflag & PARTY_LEADER` joined to `chars.charname`. `CParty::GetPartyInfo` is private.
- Y is the vertical axis (`distance`'s `ignoreVertical` zeroes `dY`).
- A process that was already online still has `levelSeen` from `GetMLevel`. On the first tick of this build, a synced bot whose job level is above that saved value cheers once.
- An NPC offer that never started a cutscene is cleared in process. No client packet does that.

## Test plan (M1RV)

Log level has to include debug.

1. Invite a bot while the party leader is in another zone. The log is `joins <Name>'s party`, or `joins party <id>` if the name is not in `accounts_parties`. The out-of-band leave line uses the same name.
2. Start a gather. On a timeout, a broken point, death, or joining a party, the bot is not left in the cutscene or the NPC offer. A zone-out still does not send a packet. The success path still logs `gathered at` and ends the cutscene.
3. Stand next to one bot party on a slope, not in it. Wait until one bot's job level rises (including under level sync). Within 60 seconds, `/say` `gz`.
   - Debug: `by level-up congrats, level N`, with N the job level.
   - `/say` `hi` from the same spot: `by close range`.
4. Fill a bot's bag with kept crystals and one sellable stack, with a few free slots. It does not walk to a vendor. The log is `skips shopping: selling would free 1 slot`, and it does not try again for 30 minutes. With no free slots and one sellable stack, it does make the trip. With three sellable stacks, it makes the trip even during a backoff.
