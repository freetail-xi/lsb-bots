# Job PX: fixes from the sync10 soak report: BST charm roll, bait, citizen visits, rides (2026-11-28)

This worktree is `grok/job-sync` (a555eb4, sync10 plus SA4). From the sync10 hour report (51 min, BST_SOLO, CITIZEN_TRAVEL and MOVE_SHIPS on):

1. **BST charm: the logged chance isn't the real one.** 1 charm landed and 9 failed, while the chances logged were high: `Nyhna charm failed on Amphisbaena (85%)`, `Olympe … Nival Raptor (76%)`, `Fatira … Phlebotomic Slug (90%)`, `Dorothea … Myxomycete (88%)`. Compare the bot's estimate (BS3, `bot_bst.cpp`) with the server's real Charm resolution, step by step: the ability script, `charmCheck`/`charm` in `/home/cocien/src/server-grokbuild` (scripts and src: `battleutils::Charm`/`TryCharm`, mob charm resistance, level difference, CHR from the server's real stat, gear, the cap). Make the estimate match the server, and pick targets by the real chance. If a common mob family can't be charmed at all (Amphisbaena, Myxomycete or others), learn that and skip it.
2. **Fishing: 'Miyo stops fishing: no bait'.** A fishing BST must buy bait (and a rod if it has none) before it goes, and restock when it's low, the player way (vendors). Check the fishing supply path for BSTs and for any fisher.
3. **Citizens: 'returns home' without a visit.** 0 `visits <city>` and 4 `returns home` (Cuthbert, Durm, Ermengarde, Fonzifanza). Either the visit line is missing, or the trip ends before arriving and is still logged as a return. Log `visits` on arrival, log `turns back from <city> (<reason>)` when a trip ends early, and keep `returns home` for real returns.
4. **Rides: none in 51 minutes.** MOVE_SHIPS is on with MOVE_MISSIONS, MOVE_TOUCH and MOVE_WARPS. Check whether any route ever picks a ferry or airship, and whether citizens' trips, missions or Harem travel to Jeuno, Mhaura or Selbina would. If the planner never prices a ride as cheaper (for example the instant hop always wins, or `considerRides` is never reached), fix the costing so a ride is used where a player would use one. Add a once-an-hour `bots: rides: <n> planned, <m> boarded` census line.

Write `JOB_PX_NOTES.md` (each item: cause, file:line, fix, log lines).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors. Keep new per-tick work cheap.
