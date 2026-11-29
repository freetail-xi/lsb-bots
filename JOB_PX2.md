# Job PX2: party membership with a real player (2026-11-29)

The owner's focus: **bots playing the game and responding to players correctly.** Job PA audited every way a real player and a bot meet (`/home/cocien/src/lsb-bots-job-pa/JOB_PA_REPORT.md`, read it). These are its fix specs PA-4, PA-9, PA-10, PA-13, PA-15. Fix each one as its spec says. The matching tester plans are in `/home/cocien/src/lsb-bots-job-pa/PA_PLANS/`; copy the ones for your cases into this worktree's `PA_PLANS/` and adjust them if your fix changes what they should expect.

Where a fix sits behind `INTERACTIONS` or `LOOT_PASS` (default off), keep the default but make the switch-off behaviour sane too: no hanging trade, no lotting a real player's drop, no silent dropped order.

Other jobs running now: PB2 (party forming, `askSeekers`), HP (a Harem party with a player, and PA-1), PF (an invited bot from another zone), HH (help requests), NJ (new jobs), ES, TL, LC, OP and WF. Stay out of their areas; where your fix must touch one, keep it to a small call and note it.

Write `JOB_PX2_NOTES.md`: each case, its cause (`file:line`), the change and the test.
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

## PA-4: a bot leaves a real player's party on its own

### Case

The player is in the party. A bot still walks out, or the whole party is broken up under them. Three ways:

- The bots' levels span more than twice `PARTY_LEVEL_SPREAD` (default 6). The outlier bot leaves. Log: `leaves <player>'s party: out of band`.
- The party has not marked a camp and has not filled, for `PARTY_RECRUIT_MINUTES` (default 20). Log: `party disbands: short for 20 minutes`. `disbandParty` removes the player.
- On a split server, members whose leader is a bot on the other map leave after 60 seconds. Log: `leaves the party: leader is on another map`. This does not fire when the player leads, because `playerFollowParty` is set. It does fire when the player is a member.

The house rule is that a bot never leaves a real player's party on its own.

### Cause

`bot_ai.cpp:14090` measures pool members and calls `leaveParty` at `14147`. It never reads `withPlayer`. `bot_module.cpp:3026` disbands when `!atCamp && campAvg == 0` and the recruit is old. It never reads `withPlayer`. `bot_ai.cpp:15190` leaves when `playerFollowParty == 0` and the leader is not on this process. A real member does not set `playerFollowParty`.

Mission, hourglass, and bag walks already return early when `withRealPlayer` is true. These three do not.

### Fix

All three return when `hasRealPlayer` is true for this party or its alliance. Log once per party, not once per tick: `bots: <leader>'s party keeps <player> (short)` or `(out of band)` or `(leader on another map)`. The out-of-band bot stays. The short party keeps recruiting. The member whose bot leader zoned waits, the same way a party waits for a player leader.

Do not change PB2's camp bands or `askSeekers`. The disband guard is the only edit in `formParties`.

### Test

A real player joins a bot party that is not at a camp. After the usual 20 minutes the log has the "keeps" line and the player is still in the party. A bot who levels out of the band stays. `PA_PLANS/no-self-leave.json` covers the first minute. The 20 minute watch is manual.

---

## PA-9: "follow me" does not cross a zone when a bot leads

### Case

The player is in the party and is not the leader. They say "follow me" or "come here" and zone. The bots stay. Same zone, after camp is broken, they do follow. A camp spot that is still set beats the follow and they walk back to camp.

PF is the other shape: the player invited the bot, so the player is the leader, `notePlayerFollow` runs, and the walk never starts. Do not redo that. This case never enters `notePlayerFollow`, because `playerLeadOf` is empty when a bot leads (`bot_ai.cpp:12928`).

### Cause

`playerFollowParty` is set only from `notePlayerFollow`, which returns at `13031` when `playerLeadOf` is empty. The zone-line walk lives in `walkToRealLeader` (`13108`) and is called only when `playerFollowParty != 0` (`15893`).

A follow order sets `followId` and breaks camp (`bot_combat.cpp:3935`). The same-zone walk is `followOrDynamis` at `bot_ai.cpp:15928`, but only after `campSpot` has been preferred (`15920`). `walkToRealLeader` has the same camp return at `13128`.

### Fix

A follow order whose subject is a real party member uses the same zone-line walker as a player leader, including the 60 second stall and the one-line log PF asks for when the route fails. A camp spot does not override that order. Clearing the order, or "stay", stops it. Do not instant-travel past a zone line PF is supposed to walk.

PF should also log, and not treat as success, the three returns in `walkToRealLeader`: camp (`13128`), dead or mog house or bad status (`13156`), and zone id 0 (`13170`). Dead is PA-2's raise walk. The other two are PF's "log once and fall back".

### Test

A bot leads, in Southern San d'Oria. The player is in West Ronfaure, accepts the invite, and says "follow me" in party chat. The bot zones and arrives within a few minutes, with a walk line in the log. A camp marker in the city does not turn them around. `PA_PLANS/follow-member.json`. The runner's `goto` only walks x,z, so the player starts on the Ronfaure side.

---

## PA-10: the player cannot take the lead

### Case

The player is in a pool party a bot leads. They say "lead" or "make me leader". Nothing happens. The party menu cannot do it either: only the current leader's client sends `0x077`. Until they lead, PA-1 and PA-9 are how the party behaves.

### Cause

`keyAllianceTakeLead` (`bot_keyalliance.cpp:679`) returns immediately when `KEY_ALLIANCE` is off. When the switch is on, a cohort-0 bot returns at `702` without sending the packet, and the line is swallowed. `handPartyLead` (`254`) is the packet, and it already checks that the sender is the leader. `bot_orders.cpp` has no lead request.

### Fix

Party chat from a real member of this party, "lead", "leader", or "make me leader", makes the bot leader send `0x077` to that player. It works with `KEY_ALLIANCE` off, for a pool party and for a cohort party. Log: `bots: <leader> hands the lead to <player>`. One bot sends it. A member who is not the leader does not answer "jp only" and does not send a second packet. Refuse, with one party line, when the speaker is not in the party.

Do not take the lead away from a real player who already has it. Do not touch `formAlliance`.

### Test

A bot-led party, one real player, party chat "make me leader". The player is the leader within a few seconds and the log has the hand line. A second bot does not also send it. `PA_PLANS/take-lead.json`.

---

## PA-13: an alliance invite steals one bot

### Case

`ALLIANCE` defaults off. The player alliance-invites a bot who leads a party. The hook rewrites the packet to a party invite (`bot_module.cpp:1229`, log `taken as a party invite`). That bot leaves its party and joins the player's party as a member. The player asked for an alliance. They got one bot, and that bot's old party lost its leader.

When `ALLIANCE` is on and the bot leads, the invite is left as an alliance invite (`1189`). That path is fine.

### Cause

The rewrite is the fallback at `bot_module.cpp:1229` for every alliance solicit that did not match the key-bot decline, the real-player alliance accept, or the key-alliance accept.

### Fix

When `ALLIANCE` is off, do not rewrite. Decline the alliance invite in `think`, once, with a log: `bots: <bot> declines <player>'s alliance invite`. The bot stays with its party. Do not pull it out in the hook. When `ALLIANCE` is on, keep today's accept.

A party invite is unchanged.

### Test

`ALLIANCE` off. The player sends an alliance invite to a bot who leads a party of bots. The bot declines, stays the leader of its old party, and the log has the decline line. Nobody new is in the player's party.

---

## PA-15: an invite that is never answered

### Case

The player invites a bot who is zoning, charmed, not finished logging in, or held in a ride cutscene. The bot neither accepts nor declines. The invite stays pending. The next invite gets "cannot invite" until the bot zones. No log.

A weapon wait is the quieter cousin: a real player's invite is held for 2 minutes (`bot_ai.cpp:14461`) with no log, then accepted even if the weapon never arrived.

### Cause

`think` returns before the accept chain when the bot is zoning or `Disappear` (`13672`), charmed or `PAI` is null (`13686`), or not `loginSettled` (`13887`). `InvitePending` is left set. The death block (`13733`) has the same hole if the bot dies after the invite was stored. `routeRideHold` returns without finishing the event and without declining.

There is no module timer on `InvitePending`. Zoning clears it. Nothing else does.

### Fix

If an invite from a real player has been pending for 30 seconds and this tick still cannot accept, decline it and log once: `bots: <bot> declines <player>'s invite: <why>`, with why of zoning, charmed, logging in, cutscene, or dead. A weapon wait logs once at the start (`waiting on a weapon`) and still accepts at 2 minutes if the player has not given up. Do not decline a bot-to-bot invite any differently from today.

A decline must actually send `declineInvite`, so the player's client clears the pending invite.

### Test

Invite a bot who is mid-zone. Within about 30 seconds of it landing, either it joins or the log has the decline and a second invite is not "cannot invite". A bot who is free still accepts on the next tick, as now.
