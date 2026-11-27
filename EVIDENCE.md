# Evidence from the test server (map.out, 2026-11-27). The real player is Cocien (charid 1045), in West Ronfaure.

## 1. Call for Help: the bots never see it
There's no call-for-help line in the log at all, and no bot reaction. Nearby bots treat Cocien's mob as claimed and yield:
```
16:04:13:160 bots: Rosara yields claim with Cocien (combatTarget:530)
16:05:27:720 bots: interactions: trade 0, invite 0, emote 0, claim 1, spot 0, pass 0
```
Plus `X's party has nothing to pull: claimed` lines from Ethel and Kord. So the bots don't read the call-for-help state (the server clears the claim lock when help is called). Check how LSB marks it on the mob or battle (with `file:line`), have `combatTarget` and the yield logic treat a called mob as open to help, and log the reaction.

## 2. Invited bots never follow a real leader
a) Cocien invites Jipha:
```
16:32:49:292 Cocien sent party invite to Jipha
16:32:49:441 bots: Jipha stops solo: party invite (stopActivity:2410)
16:32:49:442 Added Jipha to Cocien's party
16:32:49:849 bots: Jipha joins Cocien's party (from zone West Ronfaure) (think:7840)
16:32:52:668 bots: Jipha says (party): yo, rdm3 here!
16:33:09:507 bots: Ririjiru says (party): Stop shouting. Hold hate, Cocien. The worm is still attacking Jipha.
16:33:53:883 bots: party brain on "Are you coming here Jipha?": no_action -> 0 job(s) (brainOutcomes:1503)
16:33:57:069 bots: Jipha says (party): yep, heading in. u okay?
```
After the join Jipha logs no follow, walk, route or fallback line, only chat. Jipha was also still fighting a worm on its own. Fix: a bot that joins a real player's party ends its own fight (or finishes it if the mob is nearly dead) and starts following the leader.
**Also fix the party brain:** "Are you coming here <bot>?" (and "come here", "where are you", "come to me", "follow me") should map to a follow/come action for that bot, not `no_action`. Today the chat model says "heading in" while the bot does nothing, so words and deeds disagree.

b) Ririjiru (a bot) invites Cocien; later the lead goes to Cocien:
```
16:09:15:775 Ririjiru sent party invite to Cocien
16:09:19:739 Added Cocien to Ririjiru's party
16:09:19:791 Ririjiru stops solo: joined a party
(16:13–16:23 Ririjiru passes loot for Cocien ~20 times: LOOT_PASS works)
16:30:57:033 bots: Ririjiru hands the lead to Cocien (keyAllianceTakeLead:629)
16:30:57 bots: Ririjiru joins Cocien's party (from zone West Ronfaure)
```
Again no follow lines afterwards. **Also a bug:** `keyAllianceTakeLead` (KEY_ALLIANCE code) handed the lead of an ordinary party to a real player. Ririjiru isn't in a Keystone/JP/Windurst cohort as far as we know; check the cohort test there, and make sure KA code only acts on cohort parties.

So, when a real player leads, a bot that joins never starts following. Either the follow path only starts for bot leaders (or only with ALLIANCE), or it runs without logging. There's no `follow` line at all for these bots.
