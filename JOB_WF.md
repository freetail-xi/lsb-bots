# Job WF: the Chocobo's Wounds hot loop (2026-11-28)

This worktree is `grok/job-sync` (sync16 plus WS). On the test server (sync16, MOVE_SERVICES on, MISSIONS on) the licence quest is in a hot loop:
- 21 'job quest wounds accept' lines from 15 bots, 6 of them twice. The pattern is: accept, then `stopped: cutscene 10093 unknown` (4 times; also `cutscene 601 unknown` 6 times), then accept again.
- After that, a bot at `Quest[3][4]Prog` = 1 logs `job quest stopped: no source for item 534` **about every 0.4 s**. That's 48,610 lines in the hour, more than half the log, from 8 bots (Ivy 8600, Durenelle 8578, Wileau 8209, Jesia 8194, …). sync15 had 26,763 an hour. Restores of the quest bit: 0.

Fix:
1. **'no source' must back off.** Find the path that logs `job quest stopped: no source for item <id>` and restarts the trip every tick. Look at the Wounds rows in `bot_job_data.h` and the runner in `bot_mission.cpp` (jobUnlock, the licence-only trip from MV6/PQ/PR/WS). A 'no source' stop sets the hour-long `jobNext` back-off (as the normal job runner does) and drops the trip. Check that every runner (job, subjob, limit break, BST, XJ, Wounds, pool missions) that can stop for 'no source' backs off and doesn't retry the same tick.
2. **The unknown cutscenes 10093 and 601.** Read the Chocobo's Wounds script and the NPCs it uses (`/home/cocien/src/server-grokbuild/scripts/quests/jeuno/Chocobos_Wounds.lua` and the zone NPC scripts). Add the right csids and options to the rows so the accept and feed steps finish their events.
3. **Item 534 (Gausebit Wildgrass) for the feeds.** Find the real player source for it in the server data (a vendor, a drop, a gathering point) and add it to the source table the runner uses. If it has no reliable player source, skip the feed step with one log line and back off, instead of spinning.
4. Write `JOB_WF_NOTES.md`: the cause of each item (file:line), the fix, and the log lines to watch.

## Rules
- The house rules in `.cursor/rules/grok-house.mdc` apply. Compile with the `build_worktree` tool and run the self-review before you finish.
- Work only in this worktree.
