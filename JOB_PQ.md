# Job PQ: findings from the sync13 hour at 1,000 bots (2026-11-28)

This worktree is `grok/job-sync` (6bb36d6). The sync13 soak hour (MOVE_FREE, MOVE_SERVICES, MOVE_SHIPS, CITIZEN_TRAVEL and BST_SOLO on; 1,000 online) was very good: avg 92 ms, no crash, no zone loops. These are the problems left:

1. **One bot retries a route 80 times an hour.** 223 'route failed' lines from 62 bots. By reason: over the hop cap 96, stuck 52, past zone 31, no progress 24, no zone line 9. Sasanopo (Famiglia) alone logged 80, almost all 'over the hop cap'. Next are Edard 15, Kazuno 14, Zakoh 13. Whatever caller asks for that route must back off (or give the errand up) after a route fails over the hop cap, and never ask for the same goal again within the hop window. Find the caller for each top bot (cohort home walk? errand? party?) and fix the retry.
2. **Citizens still choose unreachable cities:** 3 visits and 4 'turns back (no path)': Cuthbert and Ermengarde from Jeuno, Dieudonne from Bastok. RB made citizens pick only land neighbours. Check why Jeuno to X and Bastok to X still have no path (the walk-data gaps, the hop cap for a long walk, a pass the citizen lacks) and make the destination check use the same planner answer, cached per home city: plan once and keep the reachable list.
3. **Famiglia still recruits nobody:** 'Famiglia added: 0' after PZ. Trace a Famiglia leader in Windurst Woods from `formParties` to the first invite, and find what still blocks it.
4. **Rides:** 8 planned, 1 boarded, 0 misses logged. Find where planned rides drop out before boarding without a miss line (the plan replaced, the hop cap, the walk to the dock failing), log it, and fix the main cause.
5. **MOVE_SERVICES:** 3 bots accepted Chocobo's Wounds (Adanne, Fatah, Mamaroto), but none got a licence, rented or teleported in the hour. Check that the quest can finish (the feeding steps over real days?). If it takes days by design, say so in the notes.

Write `JOB_PQ_NOTES.md` (each item: cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Name local positions `standAt`, never `stand`. No `const char*` into a freeable `std::string`, and no entity pointers kept across ticks.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
