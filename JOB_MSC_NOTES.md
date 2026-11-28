# JOB_MSC notes

Conflicts were resolved in place and staged. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched. This tree was not compiled.

The placeholder gate `endgameBot(bot) || bots.POOL_ERRANDS || freshStartOn()` is gone. Both call sites use `endgameBot(bot) || poolErrandBot(bot)`, the same test `onMission` uses. `poolErrandBot` is a non-citizen whose cohort is 0 while `POOL_ERRANDS` is on, and `FRESH_START` forces that switch.

## Hunks

1. `settings/bots.lua.example` fresh-start comment: the forced keys are `PLAYER_BAGS`, `PLAYER_ITEMS`, `SUBJOB_QUEST`, `POOL_ERRANDS`, `LIMIT_BREAKS`, `MOVE_MISSIONS`, `MOVE_TOUCH`, and `MOVE_WARPS`. The following sentence still says `NATURAL_MAGIC` is forced on.
2. `settings/bots.lua.example` switches: both `NATURAL_MAGIC` and `LIMIT_BREAKS`, each once, with its own comment. `GOALS` stays above them.
3. `bots.h` `freshStartOn` comment: subjob quest, pool errands, limit breaks, and the sentence that `FRESH_START` forces `NATURAL_MAGIC` on.
4. `bots.h` switches: both `naturalMagicOn()` and `limitBreaksOn()`.
5. `bots.h` `MissionTrip`: both `subjob` and `lb`.
6. `bots.h` `Bot` fields: the subjob-quest fields and the limit-break fields.
7. `bots.h` declarations: both `subjobQuestStep` and `onLimitBreak`.
8. `bot_mission.cpp` `armMissionWait`: a subjob stop sets `subjobNext` only and returns. A job or limit-break stop sets the short `missionNext`, and a job stop also sets `jobNext`. A nation stop still uses the long backoff.
9. `bot_mission.cpp` `stopTrip`: a limit break stores `lbStop`. The line names `limit break`, `job quest`, `subjob quest`, or `mission`.
10. `bot_mission.cpp` `factIndex`: subjob rows are 3000 and up. Limit-break rows stay 2000 and up (`kLbFactCount` is 80). The two tables no longer share an index. `subjobWalk` stores `3000 + at` to match.
11. `bot_mission.cpp` `noteMission`: returns for a follow, a job quest, a subjob quest, or a limit break, so none of those log a nation line or clear the mission fail counter.
12. `bot_mission.cpp` after `jobUnlock`: both bodies. The subjob quest functions (`subjobFacts` through `subjobWalk`) and the limit-break functions (`lbFacts` through `limitBreak`). The conflict had shared the closing brace of whichever function was last. `subjobWalk` has its own brace. `limitBreak` keeps the brace before the anonymous namespace closes. `onLimitBreak` and `subjobQuestStep` stay outside that namespace.
13. `bot_goals.cpp` comment on `unlockHasRunner`: PLD through SMN have rows. The subjob quest is its own walk. Limit breaks walk when `LIMIT_BREAKS` is on. A pool bot walks the unlock rows while `POOL_ERRANDS` is on, except beastmaster.
14. `bot_goals.cpp` `missingRunner`: one switch. Subjob is `!subjobQuestOn()`. Limit and Maat are `!limitBreaksOn()` unless `endgameBot` or `poolErrandBot`. Unlock is `!unlockHasRunner` (PE's version, beastmaster excluded for a pool bot).
15. `bot_ai.cpp` appetite gate: a job, subjob, or limit-break trip is left in place. A closed gate still drops a nation trip, and an open gate still calls `onMission`.

## Also checked, not a conflict hunk

`think` still calls `subjobQuestStep`, then `onJobUnlock`, then `onLimitBreak`, then the mission gate. The switch off still drops a leftover limit-break trip before that gate.

One `bot.mission` slot. Each special runner returns while another special trip is set, which is the job-versus-break fix extended to the subjob quest:

- `jobUnlock` returns while the trip is a subjob quest, and returns while it is a limit break before it would pause another walk.
- `subjobWalk` returns while the trip is a job quest or a limit break.
- `limitBreak` returns while the trip is a job quest or a subjob quest.
- `onMission` returns while the trip is a job quest, a subjob quest, or a limit break, so a pool mission does not drop that trip when `MISSIONS` is off or the bot is outside the mission gate.
- `countPoolMissionStep` skips a job, subjob, or limit-break trip, so it does not count toward the six-bot cap.
- The `(pool) starts mission` line in `runFact` is not printed for a job, subjob, or limit-break trip. Maat's battlefield row would otherwise log a San d'Oria mission, because that fact's mission id is the job.
- Claiming a trip clears the other two flags (`jobUnlock`, `armSubjob`, `armLimit`).
- `circleOfTrip` reads the 2000 table only when the trip is a limit break. A subjob trip has no circle.

A plain nation walk, including a pool errand, can still be paused by a job quest or a subjob quest, and a limit break still drops one when that break actually starts. Those are the runners' existing takeovers of a nation trip. Once the slot is a job, subjob, or limit break, the pool mission runner does not take it back.
