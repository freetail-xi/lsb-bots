# JOB_MSE notes

Conflicts were resolved in place and staged. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched. This tree was not compiled.

`exJobGate` is `endgameBot(bot) || poolErrandBot(bot)`. The placeholder `endgameBot(bot) || bots.POOL_ERRANDS || freshStartOn()` is gone. `poolErrandBot` is a non-citizen whose cohort is 0 while `POOL_ERRANDS` is on, and `FRESH_START` forces that switch.

Expansion job trips are job trips. Door rows are stored at 4000 and up. Expansion quest rows are stored at 5000 and up. Limit breaks stay 2000 and up (`kLbFactCount` is 80). Subjob rows stay 3000 and up. `factIndex` and the index `jobUnlock` writes use the same bases.

## Hunks

1. `settings/bots.lua.example` fresh-start comment: the forced keys are `PLAYER_BAGS`, `PLAYER_ITEMS`, `SUBJOB_QUEST`, `POOL_ERRANDS`, `LIMIT_BREAKS`, `JOB_UNLOCKS_EX`, `MOVE_MISSIONS`, `MOVE_TOUCH`, and `MOVE_WARPS`. The following sentence still says `ENDGAME_WAKE` is treated as on, and the next sentence still says `NATURAL_MAGIC` is forced on.
2. `settings/bots.lua.example` after `SUBJOB_QUEST`: both `BST_SOLO` and `JOB_UNLOCKS_EX`, each once, with its own comment.
3. `bots.h` `freshStartOn` comment: pool errands, limit breaks, job-unlocks-ex, and the sentence that `FRESH_START` forces `NATURAL_MAGIC` and `ENDGAME_WAKE` on. This line was not a conflict. It lists the same forced switches as the example file.
4. `bots.h` switches: `bstSoloOn()`, then `jobUnlocksExOn()`, `expansionOpen`, and `expansionBlockReason`. The inventory comment still says a pool bot earns Gobbiebag while `POOL_ERRANDS` is on.
5. `bots.h` after `endgameBot`: `poolBot`, `poolErrandBot`, and `poolStagger`, then `exJobGate` as `endgameBot(bot) || poolErrandBot(bot)`.
6. `bot_goals.cpp` `unlockHasRunner`: one function. Jobs 7–15: an endgame bot has every one of them, a pool errand bot has the others, and beastmaster is that pool bot with a BST card while `PLAYER_JOBS` is on. Jobs 16–22: `jobUnlocksExOn()` and `expansionOpen` and `exJobGate`. `limitQuestAccepted` and `limitReady` stay after it. `missingRunner` is the one switch: subjob is `!subjobQuestOn()`, limit and Maat are `!limitBreaksOn()` unless `endgameBot` or `poolErrandBot`, and unlock is `!unlockHasRunner`.
7. `bot_goals.cpp` `prepareGoals`: a current unlock sets `jobWant` when `unlockHasRunner` is true. That covers a pool classic unlock, the BST card, and an expansion unlock whose switch, flag, and gate pass.
8. `bot_gear.cpp` `takeJob`: a locked job sets `jobWant` for an endgame bot, for a pool errand bot on jobs 7–15 other than beastmaster, or for a pool errand bot on an expansion job while `JOB_UNLOCKS_EX` is on. Beastmaster is still not started here.
9. `bot_mission.cpp` includes: `ability.h`, `luautils.h`, and `recast_container.h`.
10. `bot_mission.cpp` forward declarations: `kLbFactCount` and `lbFactAt`, and `factFrom`, `jobFactRows`, `doorFactRows`, `exFactRows`. Door indexes are `kDoorFactBase` (4000). Expansion quest indexes are `kExFactBase` (5000).
11. `bot_mission.cpp` `jobUnlock` gate: both switches off returns. Otherwise `cohort` is `endgameBot` and `pool` is `poolErrandBot`. Classic walks need `PLAYER_JOBS`. Expansion walks need `JOB_UNLOCKS_EX`. Anyone else, a citizen, an hourglass, or a bag drops a job trip. The login stagger still runs for a pool bot.
12. `bot_mission.cpp` job choice: a locked BST card is chosen when `PLAYER_JOBS` is on and `jobWant` is unset or already beastmaster. A different `jobWant` still walks, so a BST card is not pulled off another unlock, including an expansion job. Classic `jobWant` needs `PLAYER_JOBS`. Expansion `jobWant` stays selectable with the switch off, so `rowsFor` can still log `no unlock quest yet`. The plan scan is the endgame scan. A pool bot scans only while `JOB_UNLOCKS_EX` is on, and `jobAllowed` still refuses PLD–SMN on that scan.
13. `bot_mission.cpp` before a job quest pauses another walk: a limit-break trip returns, then the reward-bag check. A full bag sets `jobNext` and drops a job trip. It does not drop the limit break, because that return is first.

## Also checked, not a conflict hunk

`think` still calls `subjobQuestStep`, then `onJobUnlock` while `PLAYER_JOBS` or `JOB_UNLOCKS_EX` is on, then `onLimitBreak`, then the mission gate. The switch off still drops a leftover limit-break trip before that gate.

One `bot.mission` slot. An expansion quest sets `job` and clears `subjob` and `lb`. Each runner returns while another special trip is set:

- `jobUnlock` returns while the trip is a subjob quest, and returns while it is a limit break before it would pause another walk.
- `subjobWalk` returns while the trip is a job quest or a limit break.
- `limitBreak` returns while the trip is a job quest or a subjob quest.
- `onMission` returns while the trip is a job quest, a subjob quest, or a limit break, so a pool mission does not drop that trip.
- `countPoolMissionStep` skips a job, subjob, or limit-break trip.
- The `(pool) starts mission` line is not printed for those trips.
- `circleOfTrip` returns for a subjob trip or any fact at 4000 or above, so a door or expansion quest is not read as a classic job row or a limit break. A limit-break trip still reads only 2000 through 2079.

A plain nation walk, including a pool errand, can still be paused by a job quest. That includes an expansion unlock and the beastmaster unlock. Once the slot is a job, subjob, or limit break, the other runners do not take it back.
