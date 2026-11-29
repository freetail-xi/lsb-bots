# Code review findings, job ES

```json
[
  {
    "file": "bot_keyalliance.cpp",
    "line": 614,
    "summary": "With EVENT_SCHEDULE on, a bot alliance sent to Sky or Sea never breaks up. keyEventEntrance parks the leader in Hall of the Gods or Al'Taieu, both of which count as event zones. That sets run.sawEvent, which turns off the idle break (line 410). closeOutside skips any alliance that is in an event zone, and runOver only applies to Dynamis. Fix: once the slot is over, dissolve Sky/Sea alliances that have no real player, even if they are in the entrance zone (or at least when they are not inside the real instance), and give them a run-over rule.",
    "failure_scenario": "Keystone Tue 20:00 sky: the alliance forms and the leader travels to Hall of the Gods, which is as far as the bots go on their own. At 22:00 the slot ends. endRuns: sawEvent is true, so idle is false. closeOutside: inEvent is true, so it continues. The alliance stays in Hall of the Gods for days, those members never gather for later nights, and they never do anything else.",
    "severity": "important"
  },
  {
    "file": "bot_hourglass.cpp",
    "line": 841,
    "summary": "With EVENT_SCHEDULE on, bots can stop earning new Prismatic Hourglasses and Dynamis stops for good. A new errand may start only while eventWindow(cohort, \"dynamis\") is open, about 2.5 hours a week. In that window the bots are in their cohort parties, and holdsCohortParty returns before this gate is reached. Even when an errand does start, it pulls the bot away from that night's event. Meanwhile entryHolder needs a bot already holding the hourglass to form the Dynamis alliance. Fix: let errands run off-night, outside Dynamis windows (for example any time but the meet and the run), not only during the window.",
    "failure_scenario": "Keystone uses its hourglass on Saturday. No bot holds one now. Next Saturday's meet starts, but every member is in a party, so onHourglass returns at holdsCohortParty. entryHolder(want=\"dynamis\") returns null and the log says 'alliance waits (no entry item)' every week from then on.",
    "severity": "important"
  },
  {
    "file": "bot_schedule.cpp",
    "line": 955,
    "summary": "The owner's added section, pop notices and drop reservations, is not built. Nothing handles 'tell me when Fafnir's up' or 'reserve Ridill', there is no window or pop tell, no first-come queue, no 'we're not camping that one' reply, and no `bot_hnm_requests` table. Worse, eventAsk lists fafnir, nidhogg, behemoth, adamantoise and hnm as nouns, so 'when is fafnir' gets the weekly schedule line. Fix: build the request and reservation path (chat intents, a CREATE TABLE IF NOT EXISTS table that is loaded at startup and on change, tells on window and pop, never lotting reserved items) and document it, or mark it as deferred in JOB_ES_NOTES.md.",
    "failure_scenario": "A player tells a Harem bot 'notify me for kings' and later 'reserve Ridill'. Neither gets a confirmation. No tell comes when the window opens or on pop, and bots may lot Ridill. 'when is fafnir up?' answers 'NM hunt Friday 8pm, meet in Jeuno'.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 8200,
    "summary": "Members who 'sit the night out' stay in the alliance and get stuck at the zone line. formAlliance and entryHolder filter attendance only by party leader. refuseEvent and approachDynamis then refuse each bot whose own eventAttends hash is false. So about 15% of members in attending parties follow the alliance to the entrance and are refused again every tick. A leader who rolls 'absent' also keeps their whole party out. Fix: apply attendance when parties are built (drop absent members or leave them in town), or skip the per-bot refusal for members already in the scheduled alliance.",
    "failure_scenario": "Famiglia Wed 20:00 dynamis. Leader A attends, member B's hash is under 15. B is in A's party and in the alliance, follows to the Trail Markings, and refuseEvent clears B's path and returns true on every try. B stands outside all run while the party is one short.",
    "severity": "important"
  },
  {
    "file": "bot_schedule.cpp",
    "line": 898,
    "summary": "Attendance is re-rolled at midnight in the middle of a run that crosses into the next day. eventAttends hashes gToday.year and gToday.yday, and refresh moves gToday to the new day while consider() keeps yesterday's slot in Run. At 00:00 a different set of members becomes 'absent'. Their hunt is released (haremSteer), they are refused zoning (refuseEvent), and the markings walk is cleared (approachDynamis). Fix: hash on the occurrence's own date (keep year and yday in Live) instead of gToday.",
    "failure_scenario": "HAREM_SCHEDULE='sat 23:00 nm' (180 minutes). At 00:00 Sunday, bot X's hash changes from attending to absent. haremSteer sees night=false and calls release(X) halfway through the hunt.",
    "severity": "important"
  },
  {
    "file": "bot_schedule.cpp",
    "line": 642,
    "summary": "The 72-hour Dynamis lock can be bypassed. decide() stores its result per date, and eventNextLine decides up to 7 days ahead, before gLastDynamis is updated. A future Dynamis cached as Go then runs even if an earlier one started less than 72 hours before it. A moved-in night (movedIn) is always Go with no lock check either. Fix: check withinLock again when the occurrence actually opens (in consider() or phaseAt for Kind::Dynamis), not only in the cached decision.",
    "failure_scenario": "KEY_SCHEDULE='sat 20:00 dynamis; mon 20:00 dynamis'. On Friday a player asks 'next dynamis?', so Sat and Mon are both cached as Go while gLastDynamis is 0. Saturday runs, and Monday then runs 48 hours later.",
    "severity": "important"
  },
  {
    "file": "bot_chat.cpp",
    "line": 1724,
    "summary": "With EVENT_SCHEDULE on, ordinary requests to cohort bots are swallowed by the schedule reply. eventAsk matches any 'next', 'when' or 'time' together with sky, sea, dynamis, hunt or event (and any 'schedule'; JP 次 with 狩). The branch then hits `continue`, so the join, invite or follow handlers below never see the line. Fix: answer only clear questions (a question mark or 'when is', no invite or join verbs), or let the message fall through to the other handlers after replying.",
    "failure_scenario": "A player tells a Keystone bot 'can I join your next dynamis?'. eventAsk returns true, the bot replies 'Dynamis Saturday 2pm, meet in Bastok', and the join request is dropped. The same happens with a party line 'next time let's do sky, invite me'.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 15927,
    "summary": "Party leaders may bounce between the home city and their camp during the meet. The gather block sends the leader home only while !cohortGathered. Once they arrive it falls through, and nothing holds the party in town, so the usual head-out-to-camp branches can send it back out, and the next tick sends it home again. Fix: during eventGathering, hold attending leaders at the meet spot (return after a walk or stand when already in the home zone) instead of falling through.",
    "failure_scenario": "Keystone sky meet at 19:30. A party leader at a Gustaberg camp travels to Bastok Markets. Next tick cohortGathered is true, the branches below see partyReady and head out to a camp, then the gather block calls travel home again, until 20:00.",
    "severity": "important"
  },
  {
    "file": "bot_schedule.cpp",
    "line": 761,
    "summary": "At New Year, prune() drops yesterday's decided and moved rows. dayNumber is year*400+yday, so Dec 31 to Jan 1 is a gap of 36 days and passes the > 3 and > 2 tests. A night moved from Dec 30 to Dec 31 that runs past midnight is lost, and yesterday's slots are decided again, which can repeat the skip/move log and drop a Hours lock call. Fix: use a real day count (for example days since epoch from mktime, or a julian day) for dayNumber and prune.",
    "failure_scenario": "A Dec 30 23:00 sky night is moved to Dec 31 23:00. At 00:00 Jan 1 the gMoved row (2026/364) is pruned, consider() for yesterday no longer sees it, and the run ends an hour early.",
    "severity": "nit"
  },
  {
    "file": "bot_schedule.cpp",
    "line": 474,
    "summary": "A schedule string with the wrong event kind for its group is accepted without a warning. parseSchedule takes any of sky, sea, dynamis, nm or farm for every group, so KEY_SCHEDULE='tue 20:00 nm' or HAREM_SCHEDULE='fri 20:00 sky' parses fine but never starts anything. cohortPass returns on non-sky/sea/dynamis kinds, and haremSteer only runs on 'nm'. Fix: check the kinds allowed per group in loadBook and treat a mismatch as a bad string (log once, use the default), as the spec asks.",
    "failure_scenario": "The owner sets HAREM_SCHEDULE='fri 20:00 hunt; sat 20:00 sky'. Saturday shows as an event slot and in the 'next event' reply, but the crew does nothing, and nothing is logged.",
    "severity": "nit"
  }
]
```
