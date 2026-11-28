# Job LB notes

Limit breaks LB1 through LB5. `LIMIT_BREAKS` defaults off, in `settings/bots.lua.example` only. `settings/bots.lua` was not edited. `FRESH_START` forces the switch on (`bots.h:306`). The switch does not change `main.MAX_LEVEL`. There is no LB6.

With the switch off, think does not walk a break (`bot_ai.cpp:10191`). A trip left from when the switch was on is dropped (`bot_ai.cpp:10198`). `missingRunner` stays true, so the planner still logs those goals `not built yet` (`bot_goals.cpp:323`). Cutscenes are not kept open for a break (`bot_mission.cpp:2405`).

This tree was not compiled. The game client was not launched.

## Log lines

```
bots: <name> starts limit break <n>
bots: <name> limit break <n> done (cap <c>)
bots: <name> limit break <n> blocked (<reason>)
```

`<n>` is 1 through 5. `<c>` is the genkai the script just wrote: 55, 60, 65, 70, or 75. A genkai of 0 is read as 50.

The start line is `bot_mission.cpp:5225`, once per break, when that break becomes the one being walked. The done line is `bot_mission.cpp:5241`, when genkai has reached the cap that break sets. The blocked line is `bot_mission.cpp:5269`, once per reason per hour.

Reasons the walk uses: `party`, `missing <itemid>`, `no source`, `no path`, `level`, `main job`, `inventory`, `job`, `level cap`, `player`, `door`, `losses`.

## What the switch runs

`onLimitBreak` (`bot_mission.cpp:6029`) returns immediately when the switch is off. Think calls it only while the switch is on (`bot_ai.cpp:10191`).

A steered bot (`FRESH_START` and `GOALS`) walks only when the current goal is that break (`goalLimitRuns`, `bot_goals.cpp:890`). While the break is blocked, `chooseGoal` skips it for the hour (`bot_goals.cpp:696`) and a later level goal on the card's other job can run. `canLevel` already stops at genkai, so the blocked job is not levelled past the cap.

With `GOALS` off, `goalSteer` is false and any character who meets the script's own check walks the break. That is the alone test below.

Nothing in this walk calls `addItem` or grants gil, exp, or a win. `travel()` is not used to enter a break. Under `FRESH_START`, `MOVE_MISSIONS` is on, so a trip walks zone lines. The one teleport is Maat's own option on the testimony cutscene (`LB05` event 64, option 1), which is the quest's `setPos`.

## The five breaks

The rows are stable facts, indexes 2000 and up, so a click does not reset every tick (`factIndex` in `bot_mission.cpp`). The server scripts are the source. Quest log is Jeuno (3). Quest ids are 128 through 132.

| Break | Script check | What the bot does |
| --- | --- | --- |
| 1 In Defiant Challenge | Main level exactly 50, cap exactly 50, `MAX_LEVEL` at least 55. A bot at 51 with cap 50 cannot start it (`bot_goals.cpp:685`, `bot_mission.cpp:5653`). | Accept cutscene 79 option 1. Three `???` sets (Crawler's Nest, Garlaige, Eldieme) when `OLDSCHOOL_G1` is off. The third crumb needs a free bag slot, or the line is `blocked (inventory)`. `OLDSCHOOL_G1` on farms items 1089, 1090, and 1088. Trade all three, cutscene 81, cap 55. |
| 2 Atop the Highest Mountains | Cap 55, main level at least 51, `MAX_LEVEL` at least 60. Accept is cutscene 82 option 1. | Three `???` in Xarcabard give the frigicite key items when `OLDSCHOOL_G2` is off. When it is on, the party check runs before the click and before the fight. The leader waits at the camp until another party member is there, and the other members follow the leader. Alone, the line is `blocked (party)`. Finish is cutscene 84, cap 60. |
| 3 Whence Blows the Wind | Cap 60, main level at least 56, `MAX_LEVEL` at least 65. Accept is cutscene 85 option 1. | Click the crest `???` in Monastic Cavern, Qulun Dome, and Castle Oztroja. No fight. Finish is cutscene 87, cap 65. |
| 4 Riding on the Clouds | Cap 65, main level at least 61, `MAX_LEVEL` at least 70. Accept is cutscene 88 option 1. A decline would clear the NPC vars, so the option is 1. | The script's four char vars name one NPC each in San d'Oria, Bastok, Windurst, and Selbina or Mhaura. Each trade is one Kindred's Seal (1127). That item is not on the static drop list. The bot hunts a loaded normal mob of level at least 50 whose seal roll includes 1127 (`bot_mission.cpp:5398`). Finish is cutscene 90, cap 70. |
| 5 Shattering Stars | Main job 1 through 15, level at least 66, cap exactly 70, `MAX_LEVEL` at least 75. A later job is `blocked (main job)`. | Accept is cutscene 92. Trade the job's testimony (1426 + job − 1) for cutscene 64 option 1, which is the teleport into the arena. The battlefield is `maxPlayers = 1` on this server, so it is not a party fight. The entrance opens on a trade of that testimony, not a talk (`bot_mission.cpp` entry in `walkCircle`). A torn testimony (3 worn uses, or all of them after the era module) is dropped, because it is Rare, and another is farmed. After the win the bot walks the burning circle out and talks to Maat, cutscene 93, cap 75. |

A missing piece sets `wantedItem` so a lot can take it. If the card's other job can still gain exp, the line is `blocked (missing <id>)` and that job levels for an hour. If it cannot, the piece is bought, crafted, gathered, or hunted. No auction house. `no source` is only when nothing loaded can produce the piece.

A fight that is not Maat and not a Boreal NM under `OLDSCHOOL_G2` is a hunt for an item, not a party battlefield. Maat reuses the BCNM runner (`maatCircle`, `bot_mission.cpp:1778`). `MISSION_BCNM` can be off. The win walks out of the arena (`bot_mission.cpp:3035`) so the bot can reach cutscene 93. Losing does not grant the cap.

## How to test alone

`LIMIT_BREAKS` on, `FRESH_START` off, `GOALS` off. The character is already level 50 on an old job, genkai 50, and `main.MAX_LEVEL` is at least 55. Stand them in Ru'Lude Gardens with the three trade items already obtained the player way (1089, 1090, 1088), or leave `OLDSCHOOL_G1` off and let the `???` clicks build them. Within a minute of think the log has `starts limit break 1`. After the trade, genkai is 55 and the log has `limit break 1 done (cap 55)`.

Same character at 51 with genkai still 50, quest not accepted: `limit break 1 blocked (level)`. No trade is sent.

Switch off, same character: none of the three lines, and no walk to Maat for a break.

Maat, still with `GOALS` off: main job WAR through SMN, level at least 66, genkai exactly 70, a testimony with uses left in the bag or on a mob the farm list already knows. The log has `starts limit break 5`. Winning the solo fight and talking to Maat again logs `limit break 5 done (cap 75)`. A job past SMN logs `blocked (main job)`.

With `FRESH_START` and `GOALS` on, the card 75 DRK / 37 SAM reaches these only after the level steps. A blocked break logs `blocked (...)` and the other card job levels until the hour is up. SAM can move while DRK is waiting on a seal or a party.

## Review fixes

1. Fixed: `jobUnlock` returns while the trip is a limit break, and `limitBreak` returns while the trip is a job quest, so the two walks no longer retarget each other every tick.
2. Fixed: `limitBreak` clears the path and returns while a real player is in the party, drops an lb trip in an event area, and drops it when `partyAllows` fails. A member follows the leader when that leader is on the LB2 field walk.
3. Fixed: with no lb trip active, `limitBreak` returns while `lbBlockUntil` is in the future, and while `missionNext` is inside the short check gap after a stop, a backoff, or a piece fetch.
4. Fixed: the walk and `missingRunner` use `endgameBot(bot) || bots.POOL_ERRANDS || freshStartOn()`. A bot outside that gate drops an lb trip. Pool bots are not hard-blocked. Job PE's `poolErrandBot` replaces the gate at merge.
5. Fixed: a party, a fight, being out of town, or the job-change timer sets `lbBlockUntil` to one check gap and does not log the hour block. A real job failure still blocks for an hour.
6. Fixed: under `OLDSCHOOL_G2` the party is required before the `???` click and before the NM. The leader waits at the camp until another member is within 30 yalms, and other members follow that leader instead of walking their own fight.
7. Fixed: a spawned mob still uses `GetEligibleSeals`. A despawned mob uses `m_minLevel` and `m_maxLevel`, both at least 50, and not an Abyssea band that starts at 80. The hunt skips zones the walk cannot enter and prefers the bot's current zone.
8. Fixed: a steered bot whose goal is not Limit or Maat drops the lb trip. A continued break stores its job on `lbJob` and uses that instead of the job worn now.
9. Fixed: a real player at the NPC records `player`, the Qulun door records `door`, and a full loss record `losses`, so those blocks are not logged as `no path`.
10. Fixed: `noteMission` returns when the trip is a limit break, so an lb walk does not print a nation mission line or clear the mission fail counter.

This tree was not compiled. The game client was not launched.
