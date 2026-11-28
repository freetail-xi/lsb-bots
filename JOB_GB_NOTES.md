# Job GB notes

The goal planner. `GOALS` defaults off. With it off, think does not plan, the activity roll is unchanged, and `reviewJob` still rolls extras. The card steers play only when `GOALS` and `FRESH_START` are both on. `GOALS` alone still prints one named bot's list.

Citizens are not steered. The planner does not call `travel()`, does not call `addItem`, and does not grant exp. Parties from level 10 are "find a party" (the seeking flag). Where that party forms is not chosen here. `settings/bots.lua` was not edited. Only `settings/bots.lua.example`.

This tree was not compiled. The game client was not launched.

## Switch off

`bots.h:256` `goalsOn()` is `settingOr("bots.GOALS", false)`. A missing key is off.

When that is false, `prepareGoals` is not called (`bot_ai.cpp:9214`). `goalSteer` stays false, so:

- `goalUnlockRuns` and `goalMissionRuns` (`bot_goals.cpp:723`, `bot_goals.cpp:736`) both return true. `onJobUnlock` and `onMission` are reached under the same conditions as before (`bot_ai.cpp:9220`, `bot_ai.cpp:9224`).
- `pursueGoalJob` returns immediately (`bot_goals.cpp:709`).
- Activity weights are not scaled (`bot_ai.cpp:4004`). The 3 minute gap is not extended (`bot_ai.cpp:2446`).
- `ensurePlan` builds the same extras as before. `card` is false (`bot_gear.cpp:724`). `takeJob` and `partyJob` do not look at the card (`bot_gear.cpp:1519`, `bot_gear.cpp:1603`). `reviewJob` still rolls (`bot_gear.cpp:1671` is not taken).

`FRESH_START` on with `GOALS` off is the same. Job FA's paths are unchanged until the planner is turned on.

## Switch on, without FRESH_START

`prepareGoals` reads the card once per login and can print it. `goalSteer` stays false (`bot_goals.cpp:662`), so jobs, missions, weights, and the gap stay as they were. This is the print-only path.

## Switch on, with FRESH_START

`goalSteer` is set for a non-citizen who has a list, and it stays set when no step is current. Citizens are not steered. A named citizen can still be printed.

### The card

`loadCard` (`bot_goals.cpp:451`) reads `card_job`, `card_level`, `card_subjob`, `card_sublevel`, `start_job`, `play_style`, and `personality`. `card_job` 0 uses `bot_pool.job` and `bot_pool.level`. A NULL sub level is half the card level (75 becomes 37). The level used for the ladder is capped at 75. There is no path to 99.

A NULL support job uses the same pick as `ensurePlan` (`pickSupport` in this file, copied from `bot_gear.cpp`). A stored `subjob` or `card_subjob` wins. `start_job` 0 uses the same race table as `freshStartJob`: a Galka (race 8) DRK starts MNK, anyone else starts WAR.

`play_style` NULL is rolled once to 0, 1, or 2 and stored, the same write catch-up uses. A value outside 0–2 is regular.

### The ladder

`buildGoals` (`bot_goals.cpp:533`). For 75 DRK / 37 SAM, start job WAR (MNK for a Galka), `SUBJOB_QUEST_LEVEL` 18, `ADVANCED_JOB_LEVEL` 30, the list is:

1. WAR to 18
2. subjob quest
3. WAR to 30
4. unlock DRK
5. unlock SAM
6. DRK to 50
7. limit break 1
8. DRK to 55
9. limit break 2
10. DRK to 60
11. limit break 3
12. DRK to 65
13. limit break 4
14. DRK to 66
15. Maat
16. DRK to 75
17. SAM to 37

The design's combined rows ("DRK to 55, then LB2") are split so a blocked break can move on. A card whose home job is already a starting job has no unlock for that job. Its level goals are that job through the same genkai gates, and the support job is unlocked only when it is an advanced job. A card at or under 50 has no limit break. Maat is only when the card level is above 70. Genkai starts at 50 (`bot_goals.cpp:248` treats 0 as 50). A break is done when genkai has reached the cap that break sets (55, 60, 65, 70, and 75 for Maat).

### What a goal calls

| Goal | Call |
| --- | --- |
| Level, main is already that job | The activity roll. Under `SOLO_BELOW`, solo keeps its weight. At or above it, solo's weight is added to seeking (`bot_ai.cpp:4021`) and `formParties` does the invites. The planner does not pick a zone. |
| Level, main is a different unlocked job | `takeJob` with reason `goal` (`bot_goals.cpp:709`), then the same roll. `takeJob` still requires a town, no party, and `JOB_CHANGE`. |
| Level, in a party | No activity is picked. Camp and pull already run, because the roll is only for a free bot. |
| Unlock PLD–SMN, Keystone or JP | `jobWant` is set (`bot_goals.cpp:676`) and `onJobUnlock` runs. |
| Subjob, limit break, Maat, BLU/COR/PUP/DNC/SCH/GEO/RUN, or an unlock for a pool bot | No runner. Blocked. |
| Gear | The `considerWants` call already in front of the roll. This job does not add scrolls. That is Job C. No `addItem`. |
| Bag, fewer than 5 free slots, pool bot | Blocked as `gobbiebag`. A key bot still uses the existing `onBags` walk. |
| Nation missions | `onMission`, only when the appetite below says so and the main job is at least 10. Pool bots have no runner. |

A level goal on a job that is already at genkai is skipped (`canLevel`). That is how SAM 37 is leveled while DRK is sitting on a break the bot cannot do. The walk is in list order, so an unlock that has a runner is not skipped in order to level a later job. An unlock that makes no progress for 30 minutes is blocked for an hour (`not progressing`), and the walk moves on. If nothing left can run, the last level step that can still level becomes current. Steering stays on either way, so the mission appetite gate does not fall open.

### Blocked

`blockStep` (`bot_goals.cpp:289`) sets the step's `blockedUntil` an hour ahead, writes one diary line `goal blocked: <goal>`, and logs once. The hour refreshing does not log again. The reason for a missing runner is `not built yet: <goal>`. The job runner's own hour wait (no source) is copied as `no source` (`chooseGoal`).

Log lines, and only for `bots.GOALS_LOG_BOT`:

- `bots: <name> goal <n>/<total>: <goal>`
- `bots: <name> goal blocked: <goal> (<reason>)`

The full list is printed on the first think of the login, and the current goal line is printed again after that list. A later line is printed when the current index changes. If the index passes through none (`0xFF`) and comes back to the same step, that line is printed again. The name compare is case-insensitive. An empty setting prints nobody.

### Mission appetite

`appetiteOf`. `keyRole` is tank, healer, support, or damage. None of those is a crafter, so the personality text is what changes the number. Craft and nation words match as whole words (`saysPhrase`), so "determination" and "crafty" do not count. The card job is the ladder, not a second appetite.

| play_style | Starts at | Personality mentions craft, smith, fisher, weaver, alchemy, cook, carpenter, leather, or gather | Also mentions nation or mission |
| --- | --- | --- | --- |
| 0 casual | some | none | some, if both |
| 1 regular | all | some | all, if both |
| 2 hardcore | all | some | all, if both |

- none: `onMission` is not called.
- some: `onMission` while nation mission 1-3 is not complete (`complete[2]`), and only from level 10.
- all: `onMission` from level 10. How far the runner goes is still its own switches.

A crafter who is regular therefore does 1-1 through 1-3 and skips the rest of the nation line.

### play_style on the activity roll

The gap below applies while `goalSteer` and the current goal is a level goal. The weight changes apply only once the main job is already that job. `goalSeek` reads the goal job's level, not the main job's.

| Style | Weights | Gap |
| --- | --- | --- |
| Casual 0 | Seeking, fish, craft, gather, and bazaar stay. Solo and farm are halved. | The 3 minute gap, then another 3 minutes (`bot_ai.cpp:2446`) |
| Regular 1 | The built-in weights, then the seeking move at level 10 | 3 minutes |
| Hardcore 2 | Solo and farm doubled. Fish, craft, and bazaar set to 0. | 3 minutes |

At or above `SOLO_BELOW` on the goal job, and only once the bot is on that job, solo's weight is moved onto seeking for every style. Under that level, the existing under-10 solo boost is left in place. When the current goal is not a level goal (a break is blocked and nothing else can be leveled), these multipliers are not applied, so a hardcore bot can fish while it waits. A capped home job does not steer the roll while the bot is still on it and the goal is another job.

### Job plan

`ensurePlan` (`bot_gear.cpp:724`). With both switches on, `plan.card` is set, `count` is 0, and the two extras are not rolled. Home is `bot.job` (the pool job, which the fresh-start copy stores as `card_job`). Support is the pool `subjob`, or the same pick as before when that column is NULL.

`reviewJob` returns after building that plan. It does not roll a random extra or a random support session. `takeJob` and `partyJob` accept the card home, the card support, and the card's starting job. When the list has no current goal, `pursueGoalJob` calls `takeJob` on the home job.

`JOB_CHANGE` still has to be on for `takeJob` to run. The example file leaves it true. With it off, the bot stays on the job it logged in as and the level goal for a different job waits until a change is allowed.

## Settings example

`settings/bots.lua.example:35` `GOALS = false`. `settings/bots.lua.example:36` `GOALS_LOG_BOT = ""`.

## How to test alone

1. Leave `GOALS` off and restart. No `goal` line. A bot who changes jobs still follows the old extra roll. Catch-up, if `FRESH_START` is off and `CATCH_UP` is on, is unchanged.
2. `GOALS` on, `FRESH_START` off, `GOALS_LOG_BOT` set to one name. On that bot's login the map prints `bots: <name> goal 1/<total>: <job> to <level>` and one line per later step, then the same line again for whichever step is current. No other bot prints a goal line. No `changes job` from reason `goal`. No diary line `goal blocked`.
3. Both on. The same bot's card is 75 DRK / 37 SAM, `start_job` is WAR (MNK if the race is Galka), and the character is that job at level 1. The first line is `bots: <name> goal 1/17: WAR to 18` (or MNK). The second is `goal 2/17: subjob quest`. Login grants no exp and does not unlock DRK. A kill raises WAR only.
4. Set that character's WAR to 18 and log in again. The subjob step logs once: `bots: <name> goal blocked: subjob quest (not built yet: subjob quest)`. The diary gains one `goal blocked: subjob quest`. The current goal moves to `WAR to 30`. The hour expiring on that same login does not print the blocked line again. A new login prints it once more, because the bot is built fresh.
5. A Keystone or JP bot of that card, WAR already 30, logs `unlock DRK` as current and then the existing `job quest` lines. A pool bot at the same point logs `goal blocked: unlock DRK (not built yet: unlock DRK)` and does not walk the quest.
6. A pool bot at level 10 or more, appetite not none, with `MISSIONS` on, logs `goal blocked: nation missions (not built yet: nation missions)` once. With `MISSIONS` off that diary line is not written. A key bot at level 10 with `MISSIONS` on still logs `mission accepted`. A personality that contains "blacksmith" and `play_style` 1 does not keep a mission trip once 1-3 is complete. "determination" does not count as nation.
7. `play_style` 0: after a solo trip ends, the next pick waits about 6 minutes. `play_style` 2: the roll does not take up fishing, crafting, or a bazaar while a level goal is current.

## Not built here

- The subjob quest, limit breaks, Maat, and the seven expansion job unlocks. Each is blocked with `not built yet`.
- Pool bots walking `kSteps`, nation missions, or Gobbiebag. The existing runners still return for anyone who is not Keystone or JP.
- Freezing exp at exactly 50. The level goal is done at 50 or above. LB1 is then blocked, and `takeJob` moves the bot onto the other card job when a change is allowed. A kill that lands before that change can push DRK past 50. Stopping on exactly 50 is Job E.
- Scrolls on the want list. Job C.
- Sending the party to Valkurm or Selbina. The planner only sets seeking.

## Review fixes

- play_style NULL (`bot_goals.cpp` `loadCard`): fixed. A NULL column is rolled once to 0, 1, or 2 and stored, the same way catch-up does, so `FRESH_START` still gets casual and hardcore.
- Card bot stays on the support job (`pursueGoalJob`): fixed. When the list has no current goal, `takeJob` is called on the card home.
- Every remaining step blocked (`chooseGoal`): fixed. `goalSteer` stays on while the list is non-empty, and the walk falls back to the last level step that can still level.
- Appetite gate leaves a nation trip (`bot_ai.cpp` mission call): fixed. A steered bot whose gate is closed drops a nation trip that is not a job quest, and `pursueGoalJob` does not treat that trip as a hold.
- Unlock goal never blocks (`chooseGoal`): fixed. An unlock that is current for 30 minutes without the job runner moving is blocked for an hour (`not progressing`).
- Start job refused in card mode (`takeJob`, `partyJob`): fixed. The card's start job is stored on the plan and allowed beside home and support.
- goalSeek uses the main job (`prepareGoals`, `adjustedWeights`): fixed. `goalSeek` reads the goal job's level, and the style weights apply only once the main job is that job.
- Current goal not logged (`logGoals`): fixed. The current line prints after the full list, and `goalLoggedAt` resets when the index is `0xFF`.
- Appetite words are substrings (`craftLife`, `nationLife`): fixed. The words match as whole words, so "determination", "crafty", and "cookie" do not change appetite.
- Nation-mission gap with `MISSIONS` off (`noteGap`): fixed. The diary line is written only when `missionsOn()` is true.
