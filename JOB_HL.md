# Job HL: the Harem zone loop, and Harem still never hunts (2026-11-28)

This worktree is `grok/job-sync` (2d27622). It includes Job HN (cohort parties seed separately, so Harem parties can form, plus the 'no pick (<reason>)' line and a cohort home walk); HN isn't on the test server yet. The sync9 soak hour (HAREM, HAREM_NM on; HAREM_HOME 'jeuno'; 18 of 25 online):

- **The biggest zone-loop source:** `zone loops: (home, recruit) 202, (harem) 25, …`. Almost all of it is Harem members bouncing between a camp zone and Lower Jeuno about **40 times an hour each**: Maraine 40, Fezali 40, Fayanne 37 and Totoliru 36 (Davoi ↔ Lower Jeuno), Zelique 28 (Bostaunieux Oubliette ↔ Lower Jeuno), Cyrha 24 (Quicksand Caves ↔ Lower Jeuno), and Rirri 18 [harem]. It looks like the HAREM_HOME idle-home walk pulling members home while the recruit or camp code sends them back out.
- **Still no hunts:** 0 pick, hunt or ask lines in two hours. 2269 harem lines, mostly `recruiting (band 59-65) in zone Lower Jeuno` and logins.

## What to do
1. Find both sides of the loop (the cohort home walk in `bot_ai.cpp` and HN's new hoisted home walk; the Harem/cohort recruit, camp and `keyAllianceGather`; `haremHome`) and make them agree: a member who belongs to a recruit, party or camp isn't sent home, and the home walk only runs for a member with nothing to do. Check that HN's new home walk doesn't make this worse.
2. Make sure a Harem party forms in Lower Jeuno and that its leader reaches `haremSteer`/`pickIndex`, picks a fitting kind-0 NM for bands like 59–65, and goes. If that path still can't be reached in this tree, find why (follow it line by line) and fix it. The 'no pick (<reason>)' line must print if it doesn't pick.
3. Write `JOB_HL_NOTES.md`: the loop's cause (file:line), the fix, and the log lines that show a pick and a hunt.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result.
