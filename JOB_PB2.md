# Job PB2: no party invites in the starter zones, for every kind of bot party (2026-11-28)

The owner, playing on the test server (sync16), still gets party invites in the Ronfaures. Log, 22:18 and 22:33:
```
bots: Peggy asks Cocien: hi, need a thf for 10 in east ronfaure, want to join? (askSeekers:3616)
Peggy sent party invite to Cocien
bots: harem party Peggy: Peggy, Yuvani, Cocien (formParties:2769)
bots: Peggy says (shout): LFM 7-13, need BRD + 2 DD
```
Job PB (`JOB_PB_NOTES.md`) fixed this for **pool recruit rows only**. `askSeekers` (bot_module.cpp ~3550) keeps `here = true` (no zone gate) for cohort parties, Harem (and other city-group) parties, and pool parties with no recruit row. Peggy is a Harem bot, so her level-10 party camps in East Ronfaure and invites whoever is nearby.

Fix (no master switch, behaviour fix):
1. **The same rule for every bot party:** a party at a level-10-or-higher band forms at its band's gathering spot (PB's table: Selbina and the Valkurm entrance from 10, Jeuno from 18, and so on) and camps at the band's camps. That covers city-group parties (Harem, Keystone, Yamato, Famiglia), cohort parties, and pool parties with no recruit row. Find every place that picks a party camp or recruits (the Harem hunt and camp code, `formParties`, `startHeadOut`, `autoCamp`, `askSeekers`, the LFM shout) and route it through the one rule.
2. **Starter zones** (East and West Ronfaure, North and South Gustaberg, East and West Sarutabaruta, and the three nations' cities): no party recruiting, no LFM shouts, and no `askSeekers` tells or invites to real players there, for any bot. Below 10, bots solo or duo there as now; a duo is a friend or a group mate, never a stranger from `askSeekers`.
3. **The zone gate in `askSeekers`** applies to every offer: a real player is asked only in the party's gathering zone or camp zone. A player who asks in chat, or who is already partied or friended with the bot, keeps today's handling.
4. A Harem party already formed below 10 doesn't recruit strangers; it duos or trios inside the group.
5. Check `LFM` shouts and party diary lines use the same band and place.

Write `JOB_PB2_NOTES.md`: every recruit and camp path you found, which rule it now follows (`file:line`), and a test line: a 10-ish Harem bot near a real player in East Ronfaure makes no tell, invite or shout; at Selbina it can.
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

**Update from the owner:** this party was in **West Ronfaure**, although the tell said "east ronfaure". Check that the tell names the leader's real zone (`prettyName(PLeader->loc.zone->getName())`, zone ids 100 West / 101 East), and whether the leader and the player were in different zones when the invite went out.
