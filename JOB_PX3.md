# Job PX3: claims, loot, trades and invite requests (2026-11-29)

The owner's focus: **bots playing the game and responding to players correctly.** Job PA audited every way a real player and a bot meet (`/home/cocien/src/lsb-bots-job-pa/JOB_PA_REPORT.md`, read it). These are its fix specs PA-6, PA-7, PA-8, PA-12. Fix each one as its spec says. The matching tester plans are in `/home/cocien/src/lsb-bots-job-pa/PA_PLANS/`; copy the ones for your cases into this worktree's `PA_PLANS/` and adjust them if your fix changes what they should expect.

Where a fix sits behind `INTERACTIONS` or `LOOT_PASS` (default off), keep the default but make the switch-off behaviour sane too: no hanging trade, no lotting a real player's drop, no silent dropped order.

Other jobs running now: PB2 (party forming, `askSeekers`), HP (a Harem party with a player, and PA-1), PF (an invited bot from another zone), HH (help requests), NJ (new jobs), ES, TL, LC, OP and WF. Stay out of their areas; where your fix must touch one, keep it to a small call and note it.

Write `JOB_PX3_NOTES.md`: each case, its cause (`file:line`), the change and the test.
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

## PA-6: a bot walks onto a player's pull

### Case

A bot has already chosen a mob. A real player claims it, or is fighting it, or is standing on it. With `INTERACTIONS` off, the bot keeps the focus and keeps trying to swing. The comment at `bot_ai.cpp:827` says that is the stuck walk onto their pull. The switch defaults off (`bots.h:882`).

If the test server has turned `INTERACTIONS` on, the player already gets the yield. The fix is still to stop hiding a claim rule behind that switch.

### Cause

The yield at `bot_ai.cpp:828` is inside `if (interactionsOn())`. `leaveForPlayers` (`bot_world.cpp`) already knows a real player's claim, their fight, and `PLAYER_LEEWAY`. It is only consulted from that block.

A mob the bot has already hit stays the bot's. That is the server claim. Do not change it. Call for help stays an exception: yielding there left the caller alone (`833`).

### Fix

Yield on a player's claim, their engage, or their leeway whether or not `INTERACTIONS` is on. Keep the log `yields claim with`. `INTERACTIONS` still controls emotes and the trade cancel (PA-8 takes the trade cancel off it too). A bot assisting its own party leader is unchanged (`892`).

### Test

`INTERACTIONS` off. A bot is walking to a trivial mob. The player claims it first. The bot stops, and the log has `yields claim with <player>`. A call for help still brings bots in. `PA_PLANS/claim-yield.json`.

---

## PA-7: a bot lots the player's drop

### Case

The player is in the treasure pool. A bot who never answers stays in the random-award set. If the player passes, the bot can still win. `LOOT_PASS` fixes ordinary slots, and the test server may already have it on. Two other lots do not care: `lotMission` and `lotSubjobItem` send a lot while the player has not answered, if the bot still needs the item.

### Cause

`passLoot` (`bot_ai.cpp:9565`) returns immediately when `LOOT_PASS` is false (`9569`). The fallback `passForPlayer` (`9165`) returns when `INTERACTIONS` is false (`9167`). Both default off, so neither packet is sent.

`lotMission` (`bot_mission.cpp:1139`) lots when `shortOf`. It holds off only when the player has already lotted and another copy is open (`1157`). `lotSubjobItem` (`6579`) is the same shape (`6604`). Farm `lotPool` (`bot_eg.cpp:1039`) already passes when a real player is in the company. Match that.

### Fix

A real player in the pool means every bot passes, every tick, one slot at a time, including mission and subjob items, until the player has passed or the drop is about to expire (the 4 minute rule already in `passLoot`). No new switch. `LOOT_PASS` and `LOOT_AFTER_PASS` keep their meaning for what happens after every real player has passed. Log the pass the way `passLoot` already does. A bot who cannot answer (in a cutscene) logs once, not every tick.

### Test

`LOOT_PASS` off. The player and a bot share a kill. The bot's pass shows in the log before the player has to lot, and a pass from the player does not hand the item to the bot. A mission item the bot needs is passed the same way while the player is in the pool. `PA_PLANS/loot-pass.json`.

---

## PA-8: a trade sits there, and "sell me" gets nothing

### Case

The player targets a bot and trades gil or an item. With `INTERACTIONS` off, `declineTrade` returns without a packet (`bot_ai.cpp:9143`). The request sits. The server blocks another trade to that bot for 60 seconds (`0x032_trade_req.cpp:104`). The player asked and got nothing.

"sell me" on any channel matches no order and no shop path. A published bazaar is the era shop. A bot with no bazaar never says so.

### Cause

`declineTrade` (`bot_ai.cpp:9141`) requires `interactionsOn()`, which defaults false. The module never sends the Make packet, so a gift cannot move. That part is right. The missing Cancel is the bug.

There is no "sell me" phrase in `bot_orders.cpp` or `bot_chat.cpp`.

### Fix

Always cancel a real player's trade, and always log `declines trade with`. Do not accept gil or items. `INTERACTIONS` no longer gates this. A cutscene can wait one tick, then cancel.

On "sell me" or "trade" in say, shout, tell, or party, from a real player: if this bot has a bazaar open, one tell with the zone. If not, one tell that it has nothing for sale. Once per player per 10 minutes. No new shop.

### Test

`INTERACTIONS` off. The player trades the bot. The client shows the cancel within a couple of seconds, and the log has the decline line. A second trade is not blocked by the first. "sell me" gets one tell. `PA_PLANS/trade-cancel.json` is a log watch. The runner cannot open the trade window.

---

## PA-12: "invite me" outside the band vanishes

### Case

A level 1 tells a level 20 bot "invite" or shouts "lfp" next to a party. No invite, no refusal, no log. The player asked and got nothing.

PB2 stops bots inviting people in the starter zones. This is the player asking, at any camp, at the wrong level.

### Cause

`fitsBand` (`bot_ai.cpp:9834`) is `PARTY_LEVEL_SPREAD` (default 3) from the recruit center, and the party's span including the new level at most twice that. The chat queue and `askSeekers` both `continue` on a failure. The tell path tells the model "you have not sent an invite" (`bot_chat.cpp` around the invite push) and does not log. A Harem yes, a JP invite, and a key-alliance spot skip the band on purpose. Leave those.

A player's own party invite to a bot is accepted with no band check. That stays.

### Fix

When a real player's chat asked for an invite and `fitsBand` fails, one tell: the party's level range, and that they are outside it. Log once: `bots: <bot> declines <player>: level <n> outside <lo>-<hi>`. Do not invite. Do not apply this to a player who is already in the party.

### Test

A level 1 tells a bot whose party is level 15 or so "invite me". No invite arrives. A tell comes back with the range, and the log has the decline line. A player inside the band still gets the invite. `PA_PLANS/band-tell.json`.

---

