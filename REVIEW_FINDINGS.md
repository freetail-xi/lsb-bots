# Code review findings, job LC round 2

```json
[
  {
    "file": "bot_mission.cpp",
    "line": 7994,
    "summary": "The LB10 leader leaves the Beyond Infinity fight as soon as it starts. The server deletes the Soul Gem Clasp when the registrant enters the battlefield, so on the next tick `higherLimit` case 10 hits `!hasKi(PChar, 2053)` and goes off to fetch 5 High Kindred's Crests. If that fetch fails it calls noteLimitBlock, which drops the trip in the middle of the fight. Even with the clasp, the door check at line 8078 (`distance(door) > 20 || !partyMateNear`) is also false inside the arena and calls holdLimitCamp to walk to the door. Fix: as LB5 does (`PChar->PBattlefield == nullptr` guards), return walkLimit on the Bcnm fact, or armLimit and return true, while `PChar->PBattlefield != nullptr`. Gate the clasp fetch and the door hold on not being in a battlefield.",
    "failure_scenario": "The leader registers, enters, and the clasp is consumed (`onBattlefieldEnter` runs `delKeyItem`). Next tick: quest 137 is 1, Prog is 0, no KI 2053, so `fetch(2956,5)` runs. With ABYSSEA off, sealMob finds nothing and the normal fetch blocks with 'no source'. noteLimitBlock then calls dropTrip, the leader stops fighting Atori-Tutori, and the battlefield is lost.",
    "severity": "important"
  },
  {
    "file": "bot_camps_data.h",
    "line": 72,
    "summary": "With the default LEVEL_CAP of 75, parties camping low-level dungeons now get sent to remote camps. The new 76-99 rows list about 20 zones for the first time (Gusgen, Ordelles, Shakhrami, Crawlers' Nest, Garlaige, Eldieme, Bostaunieux, Toraimarai, FeiYin, Onzozo, Kuftal, Gustav, Boyahda and others). In `localRowCovers` (bot_ai.cpp:3326), a zone with no row used to count as covered. Now the zone is listed with only a 76+ band, so a level 20-60 camp there no longer covers, and `listedCamp` (bot_ai.cpp:3193, used at 8789 and 15194) also flips to true. Fix: skip `levelcap` rows in listedCamp and localRowCovers unless `levelCap() > 75`, or tag the rows so these zone-level checks only look at classic bands.",
    "failure_scenario": "Split mode, LEVEL_CAP 75. A level-25 party gets a findCamps camp in Gusgen Mines. Before, Gusgen had no row, so localRowCovers returned true and the local camp was used. Now the Gusgen row (80-86) does not cover level 25, so it returns false and pickPartyCamp falls through to a remote band. Default settings now choose different camps.",
    "severity": "important"
  },
  {
    "file": "bot_mission.cpp",
    "line": 7659,
    "summary": "The Beyond Infinity party rarely gets together. The 15-minute door clock starts on a member's first follow tick, even while a member who is not on the quest is still walking to Horlais Peak from far away. The leader is warped there by the moogle and runs its own 15-minute clock (line 8081), then hour-blocks with 'party', which ends every member's Follow trip. Fix: start a member's door clock only once it is in zone 139 (and near the door), and give the leader a wait that allows for members walking in, or extend it while a member is on a Follow trip toward 139.",
    "failure_scenario": "The leader warps to Horlais with option 16. A party member without quest 137 is in Jeuno, and walking there takes well over 15 minutes. The member's lbDoorAt starts at once, and at 15 minutes noteLimitBlock(10, 'party') fires. The leader has also timed out with no partyMateNear. Both block for an hour, and the next try repeats the same thing.",
    "severity": "important"
  },
  {
    "file": "bot_mission.cpp",
    "line": 7666,
    "summary": "A member that is only following the leader gets blocked as if it were doing LB10 itself. `followLimitParty` calls noteLimitBlock(bot, 10, 'party', tick) on any member following an LB10 leader, which sets that member's own lbBlockUntil to one hour, lbBlockLogged to 10, and logs 'limit break 10 blocked (party)'. Fix: on a member timeout, drop the Follow trip and use a separate follow-cooldown field without touching lbBlockUntil or lbReason. Do not log it as that bot's limit break.",
    "failure_scenario": "A member on its own LB3 step (or on no break) follows an LB10 leader and times out at the door. Its lbBlockUntil is now tick+1h, so `limitBreak`'s `tick < bot.lbBlockUntil` check skips its own LB3 for an hour, and the log wrongly says it is blocked on LB10.",
    "severity": "important"
  },
  {
    "file": "bot_mission.cpp",
    "line": 7996,
    "summary": "After a lost Beyond Infinity fight, LB10 can never be retried on a server with ABYSSEA off. The only way the bot gets the Soul Gem Clasp back is the High Kindred's Crest trade, and `sealDrop` never accepts a crest when ABYSSEA is off, so the bot blocks with 'no source' every hour forever. The server script also gives the clasp back on a plain talk (event 10045 in the 'failed BCNM' section: any option other than 0, e.g. 17, gives the clasp and warps, with an optional 1-merit cost). Kindred's Crests for LB7-LB9 have the same problem. Fix: when crests can't be had, use the 10045 talk path (option 17) to get the clasp back.",
    "failure_scenario": "Era server with ABYSSEA off. The LB10 fight is lost, so the clasp is gone and Prog stays 0. Each hour: fetch(2956,5), no seal mob, the normal fetch has no source, block. The bot never retries the battlefield, even though the script would give the clasp back for a talk.",
    "severity": "important"
  },
  {
    "file": "bot_mission.cpp",
    "line": 7972,
    "summary": "Any bot finishing Prelude to Puissance is warped to Horlais Peak, including solo bots and party members. The 'lb10 stone' trade, 'lb10 prelude done' and 'lb10 accept' all finish event 10045 with option 14, which completes the quest and calls setPos to Horlais Peak. The comment at line 7777 says 'Only the leader warps', but that only covers the clasp warp. Fix: use option 13 (it completes Prelude and starts Beyond Infinity without a warp), and keep option 16 for the leader's deliberate warp.",
    "failure_scenario": "A solo pool bot trades the Seasoning Stone and is teleported to Horlais Peak. Next tick it is in zone 139 as its own leader, `breakParty` fails, and it blocks with 'party' for an hour, stuck far from its camps. A party member doing the same lands in Horlais before its leader, the case the line-7777 comment warns about.",
    "severity": "important"
  },
  {
    "file": "bot_goals.cpp",
    "line": 1095,
    "summary": "A stale 'merits' reason can send the bot camping on the wrong goal. In `prepareGoals`, any current Limit step turns on goalLeveling while `bot.lbReason == \"merits\"`, and chooseGoal (line 958) checks the same string. lbReason is only cleared by walkLimit, meritsShort with enough merits, noteLimitDone or noteLimitBlock, so after the goal moves on (for example the planner switches the current Limit step), the old reason stays. Fix: also store the break number and job, and only apply the merits camping when they match the current step (`step.level == bot.lbBlockLogged`).",
    "failure_scenario": "LB7 goes short on merits and sets lbReason='merits'. The planner then makes another Limit step current, for example after a block elsewhere. prepareGoals sets goalLeveling=true and the bot camps instead of walking that break.",
    "severity": "important"
  },
  {
    "file": "bot_module.cpp",
    "line": 839,
    "summary": "The recruit band can come out backwards, with the low end above the high end. In lfmLine (and the recruiting log at line 3391), `hi = min(levelCap(), center + spread)` while `lo = center - spread` is not capped. A leader above LEVEL_CAP (a real player when MAX_LEVEL > 75) gives lo > hi. This was already true with the hard-coded 75; the change keeps it. Fix: clamp lo to hi as well, or clamp center to levelCap() first.",
    "failure_scenario": "MAX_LEVEL 99, LEVEL_CAP 75, real-player leader at 90, spread 5: the band is '85-75', which no bot can fill, and the LFM line asks for an impossible range.",
    "severity": "pre_existing"
  }
]
```

## Manager note
First priority is #2: with LEVEL_CAP 75 (the default), nothing about camp choice may change. Rows past 75 must be invisible to every check while levelCap() is 75. Then the Beyond Infinity fixes, checked against the server script (event 10045 options 13, 14, 16 and 17).
