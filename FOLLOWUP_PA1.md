# Follow-up for HP: PA-1

Once HP's own work is done, also fix this case from job PA's audit; it's the general form of the Harem bug.

## PA-1: a bot-led party watches the player fight

### Case

The player accepts a bot's invite, or joins a party a bot leads, and engages a mob. The bots stand there until the mob swings at someone in the party. A player who leads does not see this: their target is copied immediately.

HP is the Harem version. `haremSteer` returns before this code. A pool party, a cohort party, and a Harem member who is not the leader still go through `combatTarget`. Fixing HP does not fix this.

### Cause

`combatTarget` (`bot_ai.cpp:892`) returns the battle target of the character it was given. The call (`bot_ai.cpp:14878`) passes `partner(PChar, bot.assistId, PLeader)`. `assistId` is 0 unless someone said "assist", so the partner is the party leader. A real member's target is invisible until the aggro scan (`904`) sees the mob's battle target already inside the party.

### Fix

In a party that `hasRealPlayer`, the fight target is the leader's mob, or any real member's mob, whichever is already engaged. The first one found is enough. Do not pull a new mob. Do not take a mob a real player outside the party owns (`leaveForPlayers`). One log the first time that tick's target came from a member who is not the leader: `bots: <name> assists <player> on <mob>`.

Stay out of `haremSteer` and `askSeekers`. If the Harem leader still returns before `combatTarget`, call the same helper from the player-present branch HP adds, instead of pasting a second scan.

### Test

A level-10 player accepts an invite from a bot-led party in the same zone and engages a trivial mob. A bot engages that mob within 2 seconds, before it has swung, and the log has the assist line. A Harem party with a real player still belongs to HP's test. `PA_PLANS/assist-member.json`.

---

