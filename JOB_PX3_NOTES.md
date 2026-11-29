# Job PX3 notes

Work is on `b563abb` (the full module the other jobs are using). The job's line numbers match that tree. This worktree had been checked out at `origin/freetail`, which does not contain these functions, so the branch was moved onto `b563abb` before the edits. The diff against that commit is this job only.

`INTERACTIONS` and `LOOT_PASS` still default off. Neither switch is required for the yield, the pass, or the trade cancel.

## PA-6: a bot walks onto a player's pull

Cause: `bot_ai.cpp:828` (now the same line). The yield lived inside `if (interactionsOn() && ...)`. `leaveForPlayers` already knew a real player's claim, their fight, and `PLAYER_LEEWAY`, and it was only consulted from that block. The switch defaults off (`bots.h`, `interactionsOn`).

Change: the yield runs whether or not `INTERACTIONS` is on. Call for help still returns the focus (`GetCallForHelpFlag`, the next lines). A mob this bot already owns is still `ours` and is not dropped. Assisting the party leader is the block after the focus, unchanged. The log is still `bots: <bot> yields claim with <player>`. `noteInteraction("claim")` still no-ops while the switch is off.

Test: `PA_PLANS/claim-yield.json`. `INTERACTIONS` off. The player claims the rabbit the bot is walking to. The bot drops the focus and the log has `yields claim with`. A call for help still returns the focus before the yield.

## PA-7: a bot lots the player's drop

Cause: `passLoot` (`bot_ai.cpp`, was 9565) returned when `LOOT_PASS` was false. `passForPlayer` (was 9165) returned when `INTERACTIONS` was false. Both default off, so no packet went out, and a bot who never answered stayed in the random-award set. `lotMission` (`bot_mission.cpp`, the `shortOf` lot) and `lotSubjobItem` sent a lot while a real player had not answered. Farm `lotPool` already passed for `realCompany` and was left as it is.

Change: `passLoot` runs on every think. A real player in the treasure pool means one pass per tick, logged `bots: <bot> passes <item> for <player>`, including mission and subjob drops. That pass is sent while the player has not answered and the drop is under 4 minutes old, and again when the drop is older than that and still unanswered. `passForPlayer` is gone; its party-only log is not the one the plan watches. After every real player has passed, `LOOT_PASS` and `LOOT_AFTER_PASS` still decide a lot (`lots <item> after <player> passed`), and only for a drop `wantsDrop` wants. With both switches off, that lot does not happen, so a player's pass cannot hand the item to a bot who already passed. `lotMission` and `lotSubjobItem` pass instead of lotting, or leaving the slot unanswered, when a real player is in the pool. If `passLoot` already answered a slot this think, they send nothing else. A bot in a cutscene does not send a packet and logs `cannot pass loot in a cutscene` once per cutscene, only when a drop is waiting.

Test: `PA_PLANS/loot-pass.json`. `LOOT_PASS` off. The bot's `passes ` line is in the log before the player lots. A mission item is the same path: `passLoot` does not look at the item kind, and the mission lot is not sent while the player is in the pool.

## PA-8: a trade sits there, and "sell me" gets nothing

Cause: `declineTrade` (`bot_ai.cpp`, was 9141) returned when `INTERACTIONS` was off or the bot was in a cutscene, so the Cancel packet was never sent. The server then blocks another trade for 60 seconds. There was no "sell me" or "trade" phrase in chat.

Change: a real player's trade is cancelled every time, and the log is `bots: <bot> declines trade with <player>`. Nothing is accepted. A cutscene waits one tick, then the cancel is sent anyway. Logout cancels the trade even when `INTERACTIONS` is off; closing a bazaar on logout stays behind the switch. On "sell me" or "trade" in say, shout, tell, or party, from a real player: one tell. A published bazaar says `My bazaar is open in <zone>.` Otherwise `I have nothing for sale.` Once per player per 10 minutes. No shop was added. A tell is answered by the bot who was told. A say, shout, or party line is answered by one bot, preferring one whose bazaar is open.

Test: `PA_PLANS/trade-cancel.json`. The runner cannot open the trade window. `INTERACTIONS` off. After the operator trades the bot, the log has the decline line and a second trade is not held by the first. `/tell <bot> sell me` gets one tell.

## PA-12: "invite me" outside the band vanishes

Cause: `fitsBand` (`bot_ai.cpp`, was 9834) is `PARTY_LEVEL_SPREAD` from the recruit center, and the party's span including the new level at most twice that. The chat queue (`bot_chat.cpp`, `levelNear` before the invite push) and the model note "you have not sent an invite" continued with no tell and no log. A Harem yes, a JP invite, and a key-alliance spot skip the band on purpose and were not changed. A player's own party invite to a bot still has no band check. `askSeekers` was not changed (PB2).

Change: when a real player's chat asked for an invite and `fitsBand` fails, and they are not already in this party, that bot sends one tell: `You're outside our level range, <lo>-<hi>.` The log is `bots: <bot> declines <player>: level <n> outside <lo>-<hi>`. No invite is queued. `<lo>-<hi>` is the band `fitsBand` actually accepts. A tell or a named line is answered by that bot. An unnamed say or shout is answered by one free bot. Someone already inside the band is still queued, and `think` still sends the invite.

Test: `PA_PLANS/band-tell.json`. A level 1 tells a bot whose party is around level 15 "invite me". No invite. The tell names the range. The log has `declines <player>: level 1 outside`.

## Self-review

Checked the four paths against the functions, not the names.

- Claim yield still returns the focus on call for help, and still returns it when `ours` owns the mob. Dropping the focus falls through to the leader assist, which was already the behaviour with the switch on. `PLeader->PAI` at that assist line was already unchecked; it was not touched.
- `passLoot` passes one slot and returns, including when the pass packet is refused, so a refused slot is retried next tick instead of moving on. The 4 minute check uses `has_value()` on the timestamp. Dead bots still answer; a cutscene does not, and the cutscene set is cleared when the event ends so the next one logs once.
- `beginLootAnswers` clears the one-slot flag at the start of that bot's loot section. `passHelpLoot` and `passLoot` may each send (the help pass does not replace the ordinary pass). `lotMission` / `lotSubjobItem` see the flag and do not add a third packet. The flag is a char id, so another bot's think does not match it.
- Trade cancel stores char ids, not entity pointers. A pool-bot partner is still not cancelled. No pending trade clears the one-tick hold.
- The sale tell and the band decline go out through `tell`, not the model, so the player does not also get a line that says nothing. "sell me" / "trade" is whole words. Yell and linkshell are not in that list. A player already in the party is not given the level refusal.
- No grants, no `settings/bots.lua` edit, no server-tree edit. `askSeekers`, Harem, JP, and the key-alliance join path were not modified.

Nothing from this pass needed a second code change. Build and the two review passes are recorded below once they finish.

## Review fixes (Claude, 2026-11-29; Grok was cut off by the Cursor limit)
- **Trades:**
  - `declineTrade` holds while the bot is in an event (the server blocks 0x033 then), with no fake "declines trade" line.
  - Logout in an event closes the trade on the server side (`PlayerTradeTransaction::cancel`).
- **Loot:**
  - `passLoot` passes only while a real player hasn't answered a young slot.
  - Once the player passes, or the drop is old, bots fall back to the normal lots and the random award.
  - With `LOOT_AFTER_PASS`, a wanted slot stays open while the player decides, so the after-pass lot is still possible.
  - At most one loot answer per tick.
- **Mission and subjob lots** (`lotMission`, `lotSubjobItem`) yield only a slot the player hasn't answered yet (`lootHeldForPlayer`), so a mission item the player passed is lotted.
- **Claims:**
  - A mob claimed by another party of the bot's alliance counts as the bot's own.
  - `leaveForPlayers` skips the bot's own party and alliance before the claimed or fighting test.
- **"Sell me":**
  - The trigger is narrowed to buying requests ("sell me", "can i buy", "trade me" and so on). Lines like "trade quest", "I'll trade you after" and "WTS" are excluded.
  - A line is consumed only when the tell actually went out, so invites and orders in the same line still work.
- **Out-of-band "lfp":** with no free bot nearby, a bot party leader with room gives the out-of-band tell.
- **Invites:** a player already in the party who asks for an invite gets the "already in your party" note.
