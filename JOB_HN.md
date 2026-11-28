# Job HN: Harem never picks an NM hunt; PB's stale party meet (2026-11-28)

This worktree is sync9 (`5e4fae4`), now on the test server, with `HAREM = true` and `HAREM_NM = true`. Two issues from the soak:

1. **Vanadiel's Harem never hunts.** Over about 35 minutes of live time on sync8, with 14 Harem bots online, wearing the linkshell and holding (levels 20–74), the only harem line was `harem skips kings (item-pop only; era_HNM_System is off)`. There were 0 picks, hunts, asks or 'asleep' lines. The only real player online is Ddd (level 1, idle). Trace `bot_harem.cpp` (`haremTick`, `haremSteer`, `pickIndex`, `fitsLevel`, `kingDue`, `sightOf`, the era windows and the 'ask players' step) and find why no ordinary NM (kind 0, and long-respawn kind 1) is ever picked for parties averaging 20–74. Check: is `haremSteer` reached (party leader? `ownMove`? the `haremHunt` gate needs `PChar->PParty != nullptr`: do Harem bots form parties at all, or sit solo in Lower Jeuno?), the level fit, the era-window timing math, whether the NM table zones are loaded on this map process, and the TK pick throttle (every 3 s). Fix it so a Harem party forms and picks a fitting NM within a few minutes. Add a once-per-10-minutes debug line per leader: `bots: harem <leader> no pick (<reason>)`.
2. **PB stale meet.** Romaumont logged `heads to Selbina … (level 14)`, then 0.2 s later `changes job RDM14/WAR50 -> DNC50/WAR50 (home)`, then `heads to Lower Jeuno … (level 50)`. The party meet is chosen before the job change, so it's stale. Choose the meet after any pending job change in the same pass (or re-choose when the job or level changes), without extra cost per tick.

Write `JOB_HN_NOTES.md` (cause of each, file:line, the fix, log lines to watch).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors. Keep new work cheap per tick (the soak is at about 200 ms per tick with ~575 bots).
