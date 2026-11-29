# Job PF: a bot invited by a real player in another zone never comes (2026-11-28)

The owner, in Valkurm Dunes, invited Pirali (RDM13, pool bot) at 22:51. Pirali accepted and logged that it was coming, then never moved. Three minutes later it was still in Konschtat Highlands, next door, with no walk, route or zone line at all:
```
22:51:00 Valkurm_Dunes DecreaseZoneCounter Pirali
22:51:04 Konschtat_Highlands IncreaseZoneCounter Pirali
22:51:07 bots: Pirali heads to Selbina to form a party (level 13) (setPartyMeet:9978)
22:51:32 Added Pirali to Slerk's party
22:51:34 bots: Pirali leaves its party for Cocien's invite (OnIncomingPacket:1239)
22:51:34 Added Pirali to Cocien's party
22:51:34 bots: Pirali joins Cocien and heads to them (Valkurm Dunes) (notePlayerFollow:13103)
22:51:38 Pirali says (party): rdm13 here. carbuncle says hi.
22:52:45 bots: Cocien's party camps at 265,-138 (setCamp:996)
22:52:50 Pirali says (party): camping here. carbuncle watching.
22:52:59 Pirali says (party): stepping away. you watch the HP.
(nothing since; still in Konschtat at 22:54)
```
Test server settings: MOVE_PARTY, MOVE_FREE on, MOVE_SERVICES off, PATH_BUDGET_MS 4.

Find and fix:
1. **Why the follow walk never starts** after `notePlayerFollow` (bot_ai.cpp ~13103): trace from there through the follow and route code. Suspects: state left from the Selbina party-meet (`setPartyMeet`) or the half-second Slerk party (meet target, `returnCamp`, `headingOut`, recruit row) overriding the follow; the route from Konschtat to Valkurm (zone line) failing quietly; the path budget starving it; the leeway or `stay` flags. Every failure must log once and fall back (zone-line walk, then the existing 60 s walk fallback), never silence.
2. **Joining a real player clears every pool-party plan:** party meet, recruit row, camp, head-out and return state, and stale `stay`.
3. **Chat must match state:** "camping here" while in another zone, and "stepping away" (an AFK line) right after joining, are wrong. A bot walking to a player says "on my way", and gives a plain ETA if asked. No AFK lines in the first 10 minutes of a party with a real player. Also the persona line "carbuncle says hi" on a level-13 RDM: a pet line for a job that can't have that pet. Check the persona/pet text picks.
4. Don't touch the Harem fight path (job HP), party forming and `askSeekers` (job PB2), help requests (job HH) or event scheduling (job ES), all running now.

Write `JOB_PF_NOTES.md`: the cause with `file:line`, each change, and a test (a real player in Valkurm invites a bot in Konschtat; the bot zones and reaches the player within a few minutes, with walk lines in the log).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

**Owner priority (2026-11-28):** personalities and chat are on the back burner; getting bots to play correctly comes first. In item 3, fix only lines that contradict game state ("camping here" in another zone, AFK lines while following a player). Skip the persona and pet-text work; note it in `JOB_PF_NOTES.md` as parked.
