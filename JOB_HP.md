# Job HP: a Harem party with a real player in it doesn't fight and doesn't move (2026-11-28)

The owner, playing on the test server (sync16, about 1,000 bots), joined Peggy's Harem party in East Ronfaure: **"they didn't attack the mob, they just watched it"**, and **"Peggy also seems to be stuck"**. This is separate from Call for Help, which worked (Lazeni answered at 22:30).

Log (everything Peggy and Yuvani printed, 22:33–22:36):
```
bots: Peggy asks Cocien: hi, need a thf for 10 in east ronfaure, want to join? (askSeekers:3616)
Added Cocien to Peggy's party
bots: harem party Peggy: Peggy, Yuvani, Cocien (formParties:2769)
bots: Yuvani says (party): hey everyone, rdm here!
bots: Peggy says (party): Between us, the gate guard here forgot my name. I must hunt.
bots: Peggy says (shout): LFM 7-13, need BRD + 2 DD
bots: Peggy says (party): The counters by the Manustery taught me to follow. I'm with you.
bots: party brain on "are you stuck Peggy?": no_action -> 0 job(s) (brainOutcomes:1576)
```
No engage, assist, pull, camp, head-out or walk line at all after the invite.

Suspect: `bot_ai.cpp` ~15071. `haremHunt` is true for any Harem bot in a party, so the leader goes to `haremSteer` (the NM-hunt path) and the normal camp/fight/assist path is skipped (`!haremHunt` at ~15083 and ~15939). With a real player in the party, nothing hunts, follows or assists. Her lines also contradict each other ("I must hunt" vs "taught me to follow"), and the party brain answered "are you stuck?" with no action.

Fix (behaviour fix, no switch):
1. **A party with a real player in it plays with that player**, whatever group the bots are from: members assist a real player's target at once (engage, cast, heal, as in a pool party with a player), and a Harem leader with a real player either runs a normal party camp or follows the player (same rule as "an alliance with a real player follows its leader"). The Harem NM hunt only runs for all-bot Harem parties.
2. Find why no one engaged when the player hit the mob: trace the assist path for a party member's battle target and fix every gate that skips it for Harem bots (`haremHunt`, `haremCamp`, `haremAttacked`, `company.player`, the idle stand).
3. **A stuck leader:** when the leader can't hunt or camp, say so once and do something (follow the player, head for the band's camp, or leave the party politely if the player says so). A party-brain "are you stuck?" with no action should get a real answer and a next step, not silence.
4. Make Peggy's party chat match what she does (no "I must hunt" while standing; no "I'm with you" while not following).
5. Don't change party forming or starter-zone recruiting: job PB2 is doing that in parallel. Keep your edits away from `askSeekers` and the camp bands.

Write `JOB_HP_NOTES.md`: the cause with `file:line`, each change, and a test line (one real player joins a level-10 Harem party; the bots engage the player's target within 2 seconds and follow the player between fights).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

**Update from the owner:** this party was in **West Ronfaure**, although the tell said "east ronfaure". Check that the tell names the leader's real zone (`prettyName(PLeader->loc.zone->getName())`, zone ids 100 West / 101 East), and whether the leader and the player were in different zones when the invite went out.
