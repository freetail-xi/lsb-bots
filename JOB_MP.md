# Job MP: MOVE_PARTY members stuck in past ([S]) zones (2026-11-28)

This worktree is `grok/job-sync` with MV4 (MOVE_PARTY) and PQ. On the test server (sync14, 1,000 bots, MOVE_PARTY on), ticks were the best yet, but MOVE_PARTY left party members stuck in past zones:
- 1,037 'route failed' in the hour (223 the hour before): 788 'past zone', 233 over the hop cap, 8 no path, 3 stuck, 3 needs boarding permit. 82 bots, and the rate climbed every 10 minutes.
- Example: Yayapiri gets stuck on a survival-guide walk in Sauromugue Champaign [S], then 'joins Fufujiru's party (from zone Sauromugue Champaign [S])', then logs 'route failed: past zone' every 60 s for an hour and never leaves. Baudry (North Gustaberg [S]) and Halilauve (Jugner Forest [S]) do the same. 12 of the 208 party joins came from an [S] zone.
- None of the 'route failed' lines carried the pfollow, camp, recruit or starter label, so the per-label counts read 0.

## Fix
1. `partyWalkZone` (and every MOVE_PARTY gate) treats a past zone, the Wings of the Goddess [S] zones (the planner already knows them as `pastZone`), the same as Sky, Sea and Dynamis. If either end of a party trip is a past zone, or the planner has no zone-line route between the two, use the old instant move (`travel`) as MOVE_PARTY's "stays instant" list does. No retry loop.
2. A member that can't reach its leader after the instant move fails, or the leader is unreachable for the hop window, leaves the party with the existing leader-away path, not a stand every 60 s.
3. Find how Yayapiri got into an [S] zone on a survival-guide walk while not on an [S] errand. If a free-time or survival-guide route takes a pool bot into a past zone without a reason, stop that (WK3 kept past zones out of routes unless the goal is in one; check MV5's and MV6's new edges respect it).
4. Put the walk label on the `route failed` line: `bots: <name> route failed (<label>): <reason>`.

Write `JOB_MP_NOTES.md` (cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Name local positions `standAt`. No `const char*` into a freeable `std::string`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
