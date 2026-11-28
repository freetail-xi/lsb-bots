# Code review findings, job HN

```json
[
  {
    "file": "bot_ai.cpp",
    "line": 7522,
    "summary": "A level-up or job change during a shop, farm, fish or craft trip can kill that trip's walk. retargetPartyMeet (called from takeJob at bot_gear.cpp:2175 and on every level-up at bot_module.cpp:1158) calls setPartyMeet or clearPartyMeet without the `busy` check formParties uses, and both call endRoute(bot.charId), which drops the bot's only zone-line route. Fix: in retargetPartyMeet, return early when the bot is busy (same `busy` expression as formParties/onPartyMeet) or on a mission, hourglass or bag trip, and only call endRoute when no other trip owns the route.",
    "failure_scenario": "A pool bot keeps partyMeet set while on an Activity::Farm trip (onPartyMeet deliberately leaves it set). It levels from 31 to 32 while farming, so partyMeetFor picks a different town. setPartyMeet sees a different zone, calls endRoute, and the farm route is dropped mid-walk. The bot stalls at a zone line and logs 'heads to …' while still on the farm activity.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 12044,
    "summary": "Solo cohort bots now zone home in the middle of a cast, while resting, or while answering a real player's follow order. The new home-walk block was moved above the CanChangeState check, followIn/followOrder, rest(), the attacked-by-PTarget fight path, the playerFollowParty walk and the holdGather/PGuide branches. The old copy (around line 12495) ran after all of those. It also runs when `active` is true, so this is not limited to empty zones. Fix: restrict the hoisted block to `!active` and to bots with no PTarget on them that can change state, and add `bot.playerFollowParty == 0`. Or leave the walk in the else-if chain and only skip standIdle for this case.",
    "failure_scenario": "A Keystone bot at 20% HP, solo in an occupied zone outside its city, would rest under the old order. Now it calls travel(home) on that tick and zones away. A Harem bot being hit by a mob that has not engaged it yet, or one in the middle of a cast, is zoned away the same way.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 12057,
    "summary": "Low-level cohort bots can bounce between the starting area and their home city. The new home walk fires in empty zones whenever the bot is outside its cohort city. It does not check bot.toStarter, SOLO_BELOW or inStartingArea. Meanwhile bot_module.cpp:1104 sends bots with toStarter to soloPlace, and reviewJob or holdForWeapon set toStarter for cohort bots under SOLO_BELOW. Fix: skip the home walk while bot.toStarter is set or the bot is below SOLO_BELOW in a starting area.",
    "failure_scenario": "A Yamato bot on its support job at level 8 (SOLO_BELOW=15) gets toStarter and travels to East Ronfaure. Nobody else is there, so on the next think the home-walk block sees it outside its cohort city and travels it home. reviewJob sets toStarter again, and the loop repeats with a zone change each cycle.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 12039,
    "summary": "Every bot in an empty zone with an open shop trip now walks it every tick, not just cohort bots. That adds pathing cost on a soak already at about 200 ms per tick with ~575 bots. The block also runs before the fight-back path, so a bot under attack keeps walking instead of fighting. The comment says it is for 'a shop the invite handler just started', but the condition is only `ownMove && !active && bot.shop`. Fix: limit it to cohort bots (botCohort(bot) != 0) and skip it when `PTarget != nullptr && PTarget->GetBattleTarget() == PChar`. The weapon-buy block at 12063 also runs before the fight-back path.",
    "failure_scenario": "Hundreds of pool bots with a restock or small-purse shop trip, in zones with no real player, used to stand idle and now pathfind every tick, which raises tick time. A pool bot attacked by an aggressive mob on the way to the vendor walks on instead of fighting back. standIdle had an exemption for exactly that case.",
    "severity": "important"
  },
  {
    "file": "bot_module.cpp",
    "line": 1968,
    "summary": "After the new reviewJob call, the rest of formParties still uses checks made at the old job level. The `leveling(PChar->GetMLevel())` filter ran before reviewJob, so a bot that just switched to a job under SOLO_BELOW is sent to a party meet for its low level instead of being skipped. Later passes skip it without clearing partyMeet, and onPartyMeet keeps walking it there. Fix: after reviewJob, check `leveling(PChar->GetMLevel())` again and call clearPartyMeet and continue if it is true.",
    "failure_scenario": "SOLO_BELOW=20. A WAR50 bot in town rolls reason 'sub' to its WHM15 support job. The filter passed at 50, reviewJob switches it to 15, and partyMeetFor(15) gives Selbina. setPartyMeet logs 'heads to Selbina (level 15)'. The bot walks there to wait for parties it can never join, and the next pass skips it as leveling without clearing the meet.",
    "severity": "important"
  },
  {
    "file": "bot_harem.cpp",
    "line": 272,
    "summary": "sightOf can miss a live NM and report 'not up'. isNm checks only the internal name whenever that name is listed, so if the internal (script/template) name matches a placeholder and only the packet name is the NM's, the mob counts as a placeholder. Fix: `const bool isNm = foldedEqual(internal, nmName) || (!shown.empty() && foldedEqual(shown, nmName));`.",
    "failure_scenario": "An NM shares its placeholder's mob template key, so getName() is the placeholder name and getPacketName() is the NM name. listed(internal) is true, so isNm = foldedEqual(placeholder, nmName) = false. sight.nm stays false, the hunt never sees the NM pop, and the spot follows the placeholder.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 7517,
    "summary": "retargetPartyMeet always aims at the town, even when the bot already stands somewhere formParties would accept for the new level. formParties first checks partyMeetZone(here, meet) and clears the meet in that case. retargetPartyMeet skips that check, so a bot in an accepted door zone or entrance is sent into the town (endRoute, a new 'heads to' line, a walk), and the next pass up to 4 s later clears it again. Fix: if partyMeetZone(PChar->getZone(), meet), call clearPartyMeet instead of setPartyMeet. Also mirror formParties' splitMode/zoneLocal check.",
    "failure_scenario": "A bot levels to the band whose door zone it is already standing in. It logs 'heads to <town>', its route is reset and it starts walking. On the next formParties pass partyMeetZone(here) is true and here != partyMeet->zone, so clearPartyMeet runs: wasted log lines and a route reset on every such level-up.",
    "severity": "nit"
  }
]
```
