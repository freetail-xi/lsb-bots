# Job PX1: party orders and the party brain (2026-11-29)

The owner's focus: **bots playing the game and responding to players correctly.** Job PA audited every way a real player and a bot meet (`/home/cocien/src/lsb-bots-job-pa/JOB_PA_REPORT.md`, read it). These are its fix specs PA-2, PA-3, PA-5, PA-11, PA-14. Fix each one as its spec says. The matching tester plans are in `/home/cocien/src/lsb-bots-job-pa/PA_PLANS/`; copy the ones for your cases into this worktree's `PA_PLANS/` and adjust them if your fix changes what they should expect.

Where a fix sits behind `INTERACTIONS` or `LOOT_PASS` (default off), keep the default but make the switch-off behaviour sane too: no hanging trade, no lotting a real player's drop, no silent dropped order.

Other jobs running now: PB2 (party forming, `askSeekers`), HP (a Harem party with a player, and PA-1), PF (an invited bot from another zone), HH (help requests), NJ (new jobs), ES, TL, LC, OP and WF. Stay out of their areas; where your fix must touch one, keep it to a small call and note it.

Write `JOB_PX1_NOTES.md`: each case, its cause (`file:line`), the change and the test.
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

## PA-2: a dead party member is left where they fell

### Case

The player dies. The healer is more than a few yalms away, which is normal. Nobody walks over, nobody casts Raise, nobody tractors. The party stays, which is right. The body stays, which is not.

### Cause

`act` casts Raise II then Raise only when the corpse is already in range (`bot_combat.cpp:3650`). There is no walk to a party corpse. `deadToRaise` (`bot_combat.cpp:3326`) only returns strangers, and the walk to them (`bot_ai.cpp:15989`) is on the idle branch, after citizen and follow have returned.

If the dead player is the leader, `walkToRealLeader` returns at `bot_ai.cpp:13156` (`isDead`) and `catchingLeader` (`15870`) skips `act` whenever the guide is more than 6 yalms away. The healer neither closes nor casts.

A search of the module finds no Tractor spell.

### Fix

A dead real player in this party, same zone, is a reason to walk, then Raise, then Tractor if the bot can cast it. The walk uses the normal follow movement, stops at cast range, and logs once: `bots: <name> goes to raise <player>`. Tractor logs once: `bots: <name> tractors <player>`. A bot who can do neither says so once in party chat ("can't raise") and does not spam.

Do not homepoint the player. Do not raise a stranger any differently from today. Do not disband on the death. PF's follow walk should treat "leader is dead" as this errand, not as a silent return. One shared helper, so PF and this job do not both edit `13156`.

### Test

A WHM bot in the player's party, about 20 yalms away, same zone. The player dies. Within 30 seconds the log has the walk line and `Raise >> <player>`, and the player has a raise pending. A bot who knows Tractor uses it when the body is outside camp. `PA_PLANS/raise-close.json` watches the log. The runner cannot kill the player, so someone has to die first.

---

## PA-3: the party brain drops a real order

### Case

`LLM_ORDERS` defaults on. The player says "cure me", "stay", "assist", or "attack" in party chat. The model returns `no_action`. Nothing is cast, nobody stays, nobody assists. The owner already saw `no_action` on "are you stuck?". HP answers that question. It does not answer these.

### Cause

After a successful brain reply, `handleChat` falls back to `planOrder` only when the line is "follow me", "come here", "come to me", "coming here", or "where are you" (`bot_chat.cpp:1654`). Any other `no_action` goes to `respond`, which is chat. The keyword parser would have matched the line.

### Fix

If the brain returns no orders, and `parse` (`bot_orders.cpp:65`) matches, run `planOrder`. Log once: `bots: order fallback <phrase>`. Do not fallback a negated follow (`followLineNegated`) or "where are you from". Do not invent a hunt out of "help". HP's stuck question can keep its own reply. This fallback is what runs when that reply did not produce an order.

Leave the model prompt alone except where it currently tells the bot to agree while doing nothing.

### Test

With `LLM_ORDERS` on, party chat "cure me" from a hurt player produces a cure, or the existing "nobody can cast that" reply. It does not produce silence. The same for "stay here": the bot stops following and the log has the fallback line. `PA_PLANS/order-fallback.json`.

---

## PA-5: "don't attack" attacks

### Case

The player says "don't attack" or "don't engage" in party chat. The bots attack. "stop" alone works.

### Cause

`parse` tests Attack (`bot_orders.cpp:165`, words `attack` and `engage`) before Stop (`169`, which includes `don't attack`). `says` matches a whole word, and "don't attack" contains attack. The same order makes "don't engage" an attack.

### Fix

Test the Stop phrases, including `don't attack` and `don't engage`, before Attack. "don't stay" should not set stay either: run the negation helper for Stay the way Follow already does. Log nothing extra when the order is Stop. The bot stops, and the existing reply can say so.

### Test

Party chat "don't attack" while a bot is fighting clears the attack. The mob is not re-engaged by that line. "attack" with a live target still engages. `PA_PLANS/dont-attack.json`.

---

## PA-11: a party member saying it out loud is ignored

### Case

The player is in the party, standing next to the bots, and says "cure me" or "follow me" with `/say`, or shouts it. Nothing happens. The same words in party chat work (when PA-3 has not dropped them). People say it out loud.

### Cause

`handleChat` runs the order block only for party chat and for a tell to a bot already in the speaker's party (`bot_chat.cpp:1843`). Say, shout, yell, and linkshell fall through to `respond`, which is chat and invites.

### Fix

A real player who shares a party with the listener, speaking in say or shout, is ordered the same way as party chat. Yell and linkshell stay chat: they are not "the people standing here". A tell to a bot in the party already works. Log the channel on the order line when it is not party chat, so a say-order is visible: `bots: order say <phrase>`.

Do not let an unnamed say from someone outside the party move the bots. HH still owns "help with X" on say and shout. "help me" stays Attack.

### Test

The player is in the party, within say range, and uses `/say cure me` while hurt. A healer casts, or replies that nobody can. A stranger's say does not. `PA_PLANS/say-order.json`.

---

## PA-14: "where are you" walks the party over

### Case

The player asks "where are you?" in party chat. The bots treat it as "come here" and start walking. "where is the camp?" and "where are you" from outside the party get no location at all.

The code comment says the phrase asks the party to come. That is the bug. "come here" already means come here.

### Cause

`parse` returns Follow for `where are you`, unless the next word is "from" (`bot_orders.cpp:188`, `whereAreYouFrom` in `bots.h`). The brain fallback includes the same phrase (`bot_chat.cpp:1656`). "where is" matches nothing. `asksAboutPlaces` only adds camp names to a chat prompt (`bot_chat.cpp:1107`).

### Fix

"where are you" is not a follow. The bot answers in the channel it was asked: its zone, and "with you" when it is within follow range. One reply, from one bot, not the whole party. "where is <name>" for a bot in the party does the same for that bot. "come here" and "follow me" stay follows. No model call required for the location. If the bot is on another map and the row is stale, say the last zone it knows, and do not invent a distance.

### Test

Party chat "where are you?" gets one reply naming the zone, and the bot does not drop its camp or start a follow. "come here" still follows. `PA_PLANS/where-are-you.json`.

---

