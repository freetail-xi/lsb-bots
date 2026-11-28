# JOB_MSD notes

Conflicts were resolved in place and staged. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched. This tree was not compiled.

Beastmaster for a pool card is Job BS's path only. The gate is the same one pool errands already use: `endgameBot(bot) || poolErrandBot(bot)`. The card check (`cardJobOf` is BST) decides that job. The pool `jobWant` path still refuses beastmaster, so the two do not both start it. A pool bot whose card is not BST does not walk it. An endgame bot still takes it from the plan.

## Hunks

1. `settings/bots.lua.example` after `PLAYER_JOBS`: both `SUBJOB_QUEST` and `BST_SOLO`, each once, with its own comment.
2. `bots.h` before `playerBagsOn`: `bstSoloOn()`, and the inventory comment that a pool bot earns Gobbiebag while `POOL_ERRANDS` is on.
3. `bots.h` `Bot` fields: the subjob-quest fields and the limit-break fields, then the card and beastmaster fields (`cardJob` through `bstFoodOn`).
4. `bots.h` declarations: `subjobQuestStep` and `onLimitBreak`, then the `bot_bst.cpp` declarations (`bstSoloer` through `bstJugName`).
5. `bot_goals.cpp` comment on `unlockHasRunner`: PLD through SMN have rows. The subjob quest is its own walk. Limit breaks walk when `LIMIT_BREAKS` is on. A pool bot walks the unlock rows while `POOL_ERRANDS` is on. Beastmaster is the BST card, and only while `PLAYER_JOBS` is on.
6. `bot_goals.cpp` `unlockHasRunner`: one function. Jobs outside 7–15 have no runner. An endgame bot has every one of those jobs. A pool errand bot has the others. Beastmaster is `poolErrandBot` and a BST card and `playerJobsOn`. `limitQuestAccepted` and `limitReady` stay after it. `missingRunner` is the one switch: subjob is `!subjobQuestOn()`, limit and Maat are `!limitBreaksOn()` unless `endgameBot` or `poolErrandBot`, and unlock is `!unlockHasRunner`.
7. `bot_mission.cpp` `jobUnlock` gate: `cohort` is `endgameBot`, `pool` is `poolErrandBot`, `poolBst` is that pool bot with a BST card. Anyone else drops a job trip and returns. The clear that set `jobWant` to 0 for a pool beastmaster is gone. It ran before the completion log, so `unlocks BST` would never have printed.
8. `bot_mission.cpp` job choice: a locked BST card is chosen when `jobWant` is unset or already beastmaster. That is the only pool start for beastmaster. The `jobWant` branch still skips beastmaster on a pool bot. A different `jobWant` still walks, so a BST card is not pulled off another unlock. An endgame bot still scans the plan.
9. `bot_ai.cpp` `rest`: `healerBeside` and `wantsRest`. An unpartied solo beastmaster then sits on low HP, or at 30% MP or under.
10. `bot_ai.cpp` solo camp scan: `profiledMobs`. While a charm is out the target list is empty, so any mob in the easy band counts, and the bot stays in the zone.
11. `bot_ai.cpp` `think`: `bstUpkeep` owns the tick when it returns true. Otherwise the kneel split stays: while Healing, `rest` decides and the cast waits. `healing` is still in scope for the return after that.

## Also checked, not a conflict hunk

`adjustedWeights` already had both. A hardcore level goal still zeroes fish and craft. For a BST main, or a BST card while `BST_SOLO` is on, the floors go back on after that (fish 28/20/12, cooking 20/14/8). Fishing still stays at 0 when `map.FISHING_ENABLE` is off or the bot is under `map.FISHING_MIN_LEVEL`.

One `bot.mission` slot. Beastmaster uses the job flag, the same trip as the other unlocks. Each runner returns while another special trip is set:

- `jobUnlock` returns while the trip is a subjob quest, and returns while it is a limit break before it would pause another walk.
- `subjobWalk` returns while the trip is a job quest or a limit break.
- `limitBreak` returns while the trip is a job quest or a subjob quest.
- `onMission` returns while the trip is a job quest, a subjob quest, or a limit break, so a pool mission does not drop that trip.
- `countPoolMissionStep` skips a job, subjob, or limit-break trip.
- The `(pool) starts mission` line is not printed for those trips.
- Claiming a job trip still clears the subjob and limit-break flags.

A plain nation walk, including a pool errand, can still be paused by a job quest. That includes the beastmaster unlock. Once the slot is a job, subjob, or limit break, the pool mission runner does not take it back.

`kBstJob` still names the job the pool `jobWant` path skips. The `POOL_ERRANDS` comment now says beastmaster runs only for a BST card.
