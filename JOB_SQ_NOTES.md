# Job SQ notes

Subjob quest, Job D. `SUBJOB_QUEST` defaults off. `FRESH_START` forces it on (`bots.h:384-387`). With the switch off, prepare still grants a subjob when `JOB_CHANGE` is off, and a job change still sets one. Nothing in this job runs.

`settings/bots.lua` was not edited. Only `settings/bots.lua.example:93-97`. This tree was not compiled. The client was not launched.

## Switch off

`subjobQuestStep` returns immediately and drops a leftover trip (`bot_mission.cpp:5241-5247`). No `starts` line and no `unlocks support jobs` line.

`subJobScript` still returns `p:unlockJob(0)`, `changesJob`, and `setsLevel` when `JOB_CHANGE` is off and the main is at `main.SUBJOB_QUEST_LEVEL` (`bot_gear.cpp`). `takeJob` still passes a sub into `mirrorJobChange`.

## Switch on

Support jobs are bit 0 of `char_jobs.unlocked`. `unlockJob(0)` sets that bit (`lua_base_entity.cpp:7300-7302`). The only place this module asks for that bit is `subJobScript`, and only while the switch is off.

`subJobScript` returns empty while the bit is clear, so prepare does not unlock or assign. Once the bit is set and `JOB_CHANGE` is off, it returns `changesJob` only: no `unlockJob(0)`, and no `setsLevel` up to the main. If that left the sub level at 0, prepare sets it from the job's own stored level.

`takeJob` clears the sub it was about to set while the bit is off. `mirrorJobChange` does not invent a sub while the bit is off. If the new main equals the current sub, it sets the sub to NONE instead of leaving the two jobs the same. After the quest script sets the bit, `takeJob` and `mirrorJobChange` (when `JOB_CHANGE` is on) set a job the character already has. They do not call `unlockJob(0)` and they do not `setsLevel` the sub up to the main.

Citizens are skipped (`bot_mission.cpp:5253-5258`). A real player in the party clears the path and the walk waits (`bot_mission.cpp:5275-5281`).

## Which quest

One character does one quest. `bots::sq::kSteps` (`bot_job_data.h:292-302`) is the whole table. The runner reads the quest log and `Quest[4][10]Prog` or `Quest[4][24]Prog`. It does not write them.

A character who has accepted or completed one stays on that one (`bot_mission.cpp:5055-5068`). The other is not offered: The Old Lady's accept requires Elder Memories still available (`The_Old_Lady.lua:27-28`), and the other way around (`Elder_Memories.lua:27-28`). The row is skipped unless that is true (`bot_mission.cpp:5315`).

Otherwise a party member who has already started one pulls the rest onto that quest, if this character can still accept it (`bot_mission.cpp:5072-5100`). With nobody started, nation picks:

- Windurst (nation 2) walks The Old Lady. Mhaura is the near port.
- San d'Oria and Bastok walk Elder Memories. Selbina is the near port.

## The Old Lady

Other Areas log 4, quest 10. Vera is npc `17797156` in Mhaura (249) at (-53.022, -3.913, 17.223).

The script has no timer. The wait between trades is getting the next item. Accept needs main level at least `main.SUBJOB_QUEST_LEVEL` (18 in `main.lua`).

| Step | Ready when | What the client sends |
| --- | --- | --- |
| Accept | Quest available, Elder Memories still available, level high enough | Talk. Option 40. `The_Old_Lady.lua:36-48`. Option 40 calls `quest:begin` |
| Rabbit tail | Accepted, `Quest[4][10]Prog` is 0 | Trade one wild rabbit tail (542). CS 135. `:69-77`, `:95-97` sets Prog 1 |
| Dhalmel saliva | Prog is 1 | Trade one cup of dhalmel saliva (541). CS 136. `:100-102` sets Prog 2 |
| Bloody robe | Prog is 2 | Trade one bloody robe (540). CS 137. `:105-109` completes the quest and calls `unlockJob(0)` |

A trigger while the quest is accepted only reminds (CS 132), or skips the items when the character already holds Gilgamesh's introductory letter (`:82-84`). That letter is not sought and not granted. The bot trades the three items.

## Elder Memories

Other Areas log 4, quest 24. Isacio is npc `17793058` in Selbina (248) at (-58.083, -0.894, -46.438). Same shape, no timer.

| Step | Ready when | What the client sends |
| --- | --- | --- |
| Accept | Quest available, The Old Lady still available, level high enough | Talk. Option 40. `Elder_Memories.lua:36-48` |
| Magicked skull | Accepted, `Quest[4][24]Prog` is 0 | Trade one magicked skull (538). CS 115. `:100-102` sets Prog 1 |
| Damselfly worm | Prog is 1 | Trade one damselfly worm (537). CS 116. `:104-106` sets Prog 2 |
| Crab apron | Prog is 2 | Trade one crab apron (539). CS 117. `:110-114` completes the quest and calls `unlockJob(0)` |

The same letter skip is on Isacio's trigger (`:87-89`) and is not walked.

## Items

Nothing is granted. No `addItem`. All six are rare, exclusive, not sellable, and not on the auction house (`sql/item_basic.sql:555-560`). No shop row sells them.

An alone bot whose farm window already contains a loaded drop uses `seekPlayerItem`, the same buy-or-farm path as a job unlock. The window is the solo one, so a level 18 does not count a level 21 dhalmel. If that farm does not start, the mission farm takes the item. A party, or a drop outside that window, uses the mission farm: the loaded-mob index, no level window, stand on the spawn, lot the drop. The walk lots that item itself. `wantsDrop` only runs when a real player is in the pool, so a party of bots would otherwise never answer. A real player within 6 yalms of that mob is yielded.

Preferred zone when a drop there is up: Buburimu (118) for The Old Lady, Valkurm (103) for Elder Memories (`bot_job_data.h`). A living drop anywhere beats a despawned spawn in the preferred zone, so a night pop is not camped while a daytime one is up. A despawned spawn in any other zone is not a destination.

| Item | Where a player gets it |
| --- | --- |
| Wild rabbit tail 542 | Mighty Rarab, Buburimu, level 15-16 |
| Cup of dhalmel saliva 541 | Bull Dhalmel, Buburimu, level 21-22 |
| Bloody robe 540 | Bogy. Night in Buburimu and Valkurm. Gusgen Mines (196) has no night restriction |
| Magicked skull 538 | Ghoul. Night in Valkurm. Gusgen and Outer Horutoto (194) have no night restriction |
| Damselfly worm 537 | Damselfly, Valkurm, level 20-21 |
| Crab apron 539 | Snipper, Valkurm, level 18-19 |

The index only sees a zone this map process has loaded. No loaded drop logs `bots: <name> subjob quest stopped: no source for item <id>` and waits an hour. That wait is `subjobNext`. A nation trip started on the same tick does not clear it. A failed subjob step sets `subjobNext` only, not `missionNext`. A bot with no matching row, including one under the quest level, sets `subjobNext` to the short check gap so the party scan is not every tick.

The walk is `goTo`, the same as a mission. `MOVE_MISSIONS` (forced on by `FRESH_START`) uses zone lines. With that switch off, `goTo` keeps its old travel.

A cutscene is finished with the row's option even when `MISSIONS` is off (`bot_mission.cpp:2281`). Option 0 would refuse the accept. Option 40 is the accept.

## Log lines

- `bots: <name> starts The Old Lady` or `bots: <name> starts Elder Memories` (`bot_mission.cpp:5348-5351`). Once, when the accept row is first taken. A character who had already accepted does not print it again.
- `bots: <name> unlocks support jobs (The Old Lady)` or `(Elder Memories)` (`bot_mission.cpp:5265-5267`). Once, on the tick after the quest script sets bit 0, and only if this character was walking that quest.

Also, not required by the job text: `bots: <name> pauses a mission walk for a subjob quest` (`bot_mission.cpp:5344`), `bots: <name> subjob quest stopped: no source for item <id>`, `bots: <name> subjob quest yields camp`.

## Where the goal planner hooks

`bots::subjobQuestStep` is declared at `bots.h:1554-1557`. It takes the same arguments as `onJobUnlock`. True means this tick is the walk.

`think` already calls it, before the job unlock, while the switch is on (`bot_ai.cpp:9844-9849`). That is the hook. Job GB's planner, at the start of `think` when the current goal is section 3 step 2, should call `bots::subjobQuestStep` and return when it returns true. `bot_goals.cpp` is not in this tree and was not edited. Calling it twice in one tick continues the same step.

## How to test alone

`SUBJOB_QUEST` on, `FRESH_START` off. One non-citizen, main level at least 18, `char_jobs.unlocked` bit 0 clear, both quests still available (log 4, quests 10 and 24 at status 0). No real player in the party.

- A Windurst bot logs `bots: <name> starts The Old Lady` and walks to Vera. It does not walk to Isacio.
- A San d'Oria or Bastok bot logs `bots: <name> starts Elder Memories` and walks to Isacio.
- Prepare does not run the `unlockJob(0)` script. A job change does not put a sub on the character before the trade CS.
- After CS 137 or CS 117, bit 0 is set by the quest script and the log is `bots: <name> unlocks support jobs (<quest>)`. The other quest stays available-but-unoffered. With `JOB_CHANGE` off, the next prepare assigns the support job with `changesJob` and does not raise that job to the main's level.
- A second bot already in a party with one who has accepted a quest logs the same quest, not the other nation's.
- `SUBJOB_QUEST` off: no `starts` line. With `JOB_CHANGE` off and level at least 18, prepare still grants the sub the old way.

The drops need the zone loaded on this process. Buburimu for the Mhaura items, Valkurm for the Selbina items, or another loaded field drop of that item.

## Not confirmed

The manager has not compiled this tree, and the client was not launched. The talk, the trade packet, and a zone line were not executed.

Option 40 is what the accept finish reads. The runner puts that value on the event end, the same field the job-unlock accepts use.

A night bogy or ghoul is stood on when no daytime drop of that item is up. That wait is the spawn, not a char var. The two quest scripts set no timer.

## Review fixes

- Subjob backoff: fixed. The wait is honored whenever the current trip is not a subjob trip, so a nation walk started on the same tick does not make the quest try again immediately.
- Support job with `SUBJOB_QUEST` on and `JOB_CHANGE` off: fixed. After bit 0 is set, `subJobScript` keeps `changesJob` and drops `unlockJob(0)`. `setsLevel` to the main stays off. A sub level left at 0 is filled from that job's stored level.
- Bot-only party lot: fixed. The walk lots the current step's item, including on the tick the fight owns, and passes a second copy once this bot has already lotted.
- Quest-mob focus: fixed. Until the bot is engaged on that mob, the walk keeps the tick and sends the attack. A camp head-out, a pull, the party-fill clear, and the hunt do not take a subjob focus.
- Despawned spawn outside the preferred zone: fixed. `farmSpotPrefer` skips a down spawn that is not in the preferred zone. No loaded source still waits an hour.
- Main equals sub while support is locked: fixed. `mirrorJobChange` sets the sub to NONE and then sets the sub level, instead of leaving the two jobs equal.
- Subjob wait versus the nation check, and the under-level scan: fixed. A failed subjob step sets only `subjobNext`. No matching row sets `subjobNext` to the short check gap, the same way a job unlock sets `jobNext`.
