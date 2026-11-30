# Code review findings, job TL

```json
[
  {
    "file": "bot_ai.cpp",
    "line": 16153,
    "summary": "With TOWN_LIFE on, a solo bot that reaches a listed city never leaves it again. The new townAct hook runs before the hunt, seekPrey and the startGather/startFishing/startCrafting rolls, and townFree has no condition that ever lets go of a healthy bot, so every 15-60 minute mood is followed by another one. Fix: limit the hook to bots that really have nothing to do (for example, only after hunt/seek found no camp, or only for a share of time or a capped number of bots), so leveling bots can still leave the city.",
    "failure_scenario": "TOWN_LIFE=true and HUNT=true. A level-10 pool bot zones into Bastok Markets on its way to a camp, or logs in there. townFree is true, townAct returns true every tick, and huntTarget and seekPrey are never reached. The bot walks, sits or bazaars in town for good and never levels.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 15942,
    "summary": "Cohort party members stop following their leader once the party is formed in the home city. The comment says a camp walk fails townAct, but townFree never looks at the leader, campSpot, or whether the guide is leaving. Fix: return false from townFree for party members whose leader is moving, has a campSpot or route, or is in another zone. Simpler still, only take a mood when the leader is also idle (partyReady is false and the leader is not travelling).",
    "failure_scenario": "A cohort party fills in Windurst Woods and the bot leader starts walking to the camp. Members are in the cohort city, have no real player in the party, and have no route of their own, so townAct returns true. They keep their walk or AFK mood and skip followOrDynamis. The leader zones out alone.",
    "severity": "important"
  },
  {
    "file": "bot_town.cpp",
    "line": 750,
    "summary": "A town bazaar bot that is blocking an NPC never steps aside. It only stands up and sits down again every 20 seconds. In yieldSpot, a sitting bot stands and returns, and yieldUntil is set 20 seconds ahead. On the next tick onBazaarSit's sit phase calls setSitting(true) again, so 20 seconds later yieldSpot finds it sitting once more. Fix: when it stands up for a yield, start the step-aside walk on the same tick, or don't push yieldUntil back in that case.",
    "failure_scenario": "A bazaar bot is sitting within 2.5 yalms of an NPC and a real player walks up to that NPC. The bot repeats stand, then sit 20 seconds later, then stand, and never moves. The spec's 'move aside if a real player comes within 2 yalms' rule is broken.",
    "severity": "important"
  },
  {
    "file": "bot_town.cpp",
    "line": 384,
    "summary": "A town bazaar mood and a real BAZAAR trip share bot.bazaar, and releasing the mood throws the real trip away. pickMood sets townBazaar=true before the walk. The think branch at bot_ai.cpp:16110 (bazaarPreferSell/startBazaar) runs before the townAct hook and can put a Jeuno trip in bot.bazaar. Next tick townDropIfBusy sees the activity, calls clearMood, then endBazaar, which runs bot.bazaar.reset() and shuts the new sit. While townBazaar is set, stopActivity also skips resetting it. Fix: clear the town mood (or townBazaar) before startBazaar or beginFarmSit, or make townFree false whenever bazaarPreferSell would fire.",
    "failure_scenario": "BAZAAR=true and TOWN_LIFE=true. A bot in Lower Jeuno rolls the Bazaar mood and walks toward its point, then bazaarPreferSell starts a real Jeuno sit. The next tick's release resets bot.bazaar and bazaarShut takes the prices down, so the real bazaar trip dies at once with no endSit reason.",
    "severity": "important"
  },
  {
    "file": "bot_town.cpp",
    "line": 336,
    "summary": "On a mood re-pick, pickMood ignores whether endBazaar actually closed the bazaar and resets townBazaar anyway. That orphans a priced bazaar. endBazaar returns early when hasBazaar() or isSettingBazaarPrices is still true, but pickMood then runs st=TownState{} and townBazaar=(mood==Bazaar). The next tick townFree sees bot.bazaar set with townBazaar false and releases the mood, and clearMood skips endBazaar because both flags are now false. Fix: if endBazaar did not finish, leave the mood unchanged and retry next tick, as clearMood's hold does.",
    "failure_scenario": "A town bazaar mood expires while the shut sequence leaves isSettingBazaarPrices set, for example after a partial price packet. The bot rolls Walk, the bazaar stays priced, and bot.bazaar (fixed=true) stays set with no owner. The bot is then excluded from town life and from abandonStuck's town exemption, and nothing closes the bazaar.",
    "severity": "important"
  },
  {
    "file": "bot_town.cpp",
    "line": 296,
    "summary": "When clearMood holds a mood (away flag still on, or the bazaar still priced), the gTown entry stays live. That entry keeps townAfk true and keeps counting in occupancy and the minute line. It is never erased after logout, because bot_module only calls townRelease once. Fix: in the hold case set st.mood=None and st.point=-1, and erase the entry on logout regardless of hold.",
    "failure_scenario": "A bot in AFK mood logs out during a cutscene, so the config packet is blocked by InEvent and the away flag stays on. Its gTown entry stays with mood Afk, keeps occupying an AFK point, is reported in 'town life: ... afk N', and townAfk mutes its chat on the next login until the old 'until' passes.",
    "severity": "important"
  },
  {
    "file": "bot_town.cpp",
    "line": 382,
    "summary": "The /away flag is sent through the real config packet, which goes into playerConfig and is saved with the character. If the server stops without townRelease running (crash, kill, or a state that was held), the bot comes back permanently /away. Once TOWN_LIFE is turned off, nothing clears it, because the off path only clears bots that have gTown state. That breaks the spec's 'off: nothing may change' rule. Fix: on login or on the off path, clear AwayFlg for pool bots, or keep away as display-only state.",
    "failure_scenario": "TOWN_LIFE=true and a bot is in AFK mood with /away set when the map server crashes. TOWN_LIFE is then set back to false. The bot logs in still /away, tells to it fail with the away message, and no code turns the flag off.",
    "severity": "important"
  },
  {
    "file": "bot_town_hold.cpp",
    "line": 12,
    "summary": "The event-night hold the spec asks for does nothing. eventGathering and eventAttends are weak stubs that always return false, so townEventHold never holds a bot. Also, with static or module archives a weak definition can win if the ES object file isn't pulled in. Fix: call the real ES API, or note in JOB_TL_NOTES that this spec requirement is unmet until job ES lands, and check that link order lets the strong symbol win.",
    "failure_scenario": "On an event night, cohort members idling in their home city roll Walk moods and wander between points, instead of staying at the gathering as the spec requires.",
    "severity": "nit"
  },
  {
    "file": "bot_town.cpp",
    "line": 686,
    "summary": "An AFK bot that finds no free AFK point freezes wherever it is for the whole mood. beginWalk sets arrived=true with a 30-second pause, but runMood's condition `st.arrived && st.mood == Mood::Afk` returns true every tick and ignores pauseUntil, so it never tries choosePoint again. The bot can end up standing in a doorway or on a gate. Fix: for this no-point case, check pauseUntil for AFK too, or leave arrived false so it retries.",
    "failure_scenario": "Three bots already hold every AFK point in Selbina when a fourth rolls AFK. It stands where it zoned in, possibly on the zone line, for up to 60 minutes.",
    "severity": "nit"
  },
  {
    "file": "bot_ai.cpp",
    "line": 4418,
    "summary": "stopActivity now keeps activitySpot and bazaar whenever townBazaar is set, even when the activity being stopped is a different one. townFree allows Activity::Seeking, so a Seeking activity stopped while a town Bazaar mood is armed (during the walk phase) leaves the Seeking activitySpot behind. townBazaarBegin later overwrites it, but other readers of activitySpot (such as abandonStuck) see a stale spot until then. Fix: guard on which==Activity::Bazaar or on the trip's fixed flag, not on townBazaar alone.",
    "failure_scenario": "A bot with Activity::Seeking rolls a town Bazaar mood, then stopActivity('stuck') runs. activitySpot still points at the Seeking target. abandonStuck or onBazaarSit's phase 0 uses the wrong spot until finishWalk resets it.",
    "severity": "nit"
  }
]
```

## Manager note
Town life is for bots with nothing to do. A bot with a reason to leave town (levelling, a camp, a party leader heading out, a real bazaar trip) must never be held by a mood. The /away flag must never outlive the mood, and must be cleared at login for pool bots. The event-night hold should use ES's real API once ES is merged; until then, note it as unmet.
