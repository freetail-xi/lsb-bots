## No source for item 534 restarted every tick

Cause: `onChocoboLicence` (`bot_mission.cpp:8315`) calls `jobUnlock` with `licenceOnly`. The hour wait in `jobUnlock` used to be skipped on that walk. A feed row needs item 534 (`bot_job_data.h:131-142`). `itemHasPlayerSource` (`bot_ai.cpp:11515`) is false for it, so the early stop (`bot_mission.cpp:6174-6178`) logged `job quest stopped: no source for item 534`, set `jobNext` an hour ahead, and returned. The next tick ignored `jobNext` and logged again, about every 0.4 s. There is no job trip on that path, so it does not call `dropTrip`. Dropping there used to cut a nation walk that was still in the slot.

The later stop (`bot_mission.cpp:6235-6240`) already set the same hour and dropped the job trip. The licence walk then started the feed again on the next tick, because the hour was not read.

Item 534 is Gausebit Wildgrass. It is not sold (Mejuone's chocobo shop is gysahl, a feather, and a dart). It is not a mob drop and not a harvest. It is an ingredient of Celerity Salad (`sql/synth_recipes.sql` recipes 73519 and 73521), not a product. The guild-points row for 534 is Herb Quus points, not a sale. No vendor, craft, gather, fish, or loaded drop was added, and the item is not granted.

Fix: the hour wait applies to the licence walk as well (`bot_mission.cpp:5939-5942`). An open job trip still continues. The next pass, with no job trip, returns before the feed is chosen. The same hour already covers the other no-source stops: the early and late job stops, the waypoint crystal (`bot_mission.cpp:5481-5483`), both subjob stops (`bot_mission.cpp:6718-6720` and `6879-6881`, read at `6822`), and limit breaks (`noteLimitBlock` at `7021`, read at `7596` before a new walk). Beastmaster food only seeks items a shop sells. Expansion unlocks use this same `jobUnlock` and already read `jobNext` when they are not the licence walk. Pool bag errands wait on `bagNext`.

## Cutscenes 10093 and 601

Cause: the wounds rows already match the quest. Accept is Brutus, cs 71, option 1 (`bot_job_data.h:130`, `Chocobos_Wounds.lua:37` and `43-46`). Feeds are the chocobo, cs 57, 58, 99, 59, 60, 64, option 0 (`Chocobos_Wounds.lua:106-122` and `154`). Those finishes do not read the option. 10093 is not a wounds event. Brutus's Chocobo on the Loose (`Chocobo_on_the_Loose.lua:29-38`) is `progressEvent(10093)` at the same priority as the accept, for a level 20 character when that quest is still available. Any finish, including a cancel, calls `quest:begin`. The unknown path (`bot_mission.cpp`, the `cutscene {} unknown` stop) cancelled it and dropped the licence trip, so the accept logged again. 601 is Gabwaleid's greeting in Selbina, Rugiette in Port San d'Oria, or Meuneille's rental menu (`bot_route.cpp:4892`, `rental_chocobo.lua:208`). It is not a wounds csid. Replacing 71 with 10093 would accept the loose quest and never send option 1.

Fix: while a job trip is up, 10093 finishes with option 0 and the trip stays (`bot_mission.cpp:2792-2794`). The loose quest begins, which that script does on every finish, and the next talk is still the wounds accept (cs 71, option 1). An unexpected 601 finishes with the cancel option and the trip stays (`bot_mission.cpp:2796-2798`). Option 0 on that event confirms a Meuneille rental. A chocobo hop already sends option 0 from `routeServiceOption` (`bot_route.cpp:6454-6456`) before `missionFinish`, so a rental the route asked for is unchanged. The feed rows were left as they are.

## Log lines

One `bots: <name> job quest stopped: no source for item 534`, then nothing further for that bot for an hour. The same line for any other item with no player source, also once an hour. No `bots: <name> job quest stopped: cutscene 10093 unknown` and no `cutscene 601 unknown` during a job trip. One `bots: <name> job quest wounds accept`. A second accept line does not follow 10093. `job quest wounds feed N` only after gausebit is in the bag and the timer is open. With no source, the feeds do not start.

## Self-review

Bugbot reported two findings on the uncommitted diff. The validator dropped both. The 601 finding is real: finishing every job-trip 601 with option 0 confirms a Meuneille rental (`rental_chocobo.lua:208`). That finish now uses the cancel option, and the trip still stays. The 10093 finding is not a bug. `OnEventFinish` runs for the cancel option (`src/map/packets/c2s/0x05b_eventend.cpp:62-63`), and the loose-quest finish does not read the option, so the old cancel already began that quest and then dropped the trip. Keeping the trip is what lets cs 71 complete.

The other no-source runners already wait out their hour and do not retry on the same tick. The early job stop still does not drop a nation trip. The licence walk reads the hour that stop sets.

Both compiles were BUILD OK (26 bot objects). The second one is the tree that cancels an unexpected 601.

## Part 2: Gausebit Wildgrass from the Crane Flies

The owner is right. Item 534 is `clump_of_gausebit_wildgrass`. Part 1 called it unsourced because the drop lists name the item, and the old check did not resolve that name. The Crane Fly template in Meriphataud Mountains (`data/zones/meriphataud_mountains/mobs.yaml:212-237`, species fly, id 827) drops it at `very_common` (`data/enums/drop_rate.yaml:14`, 240, 24.00%), plus insect wings at `common`. All 57 Crane Fly spawns are level 20-21 (for example `mobs.yaml:3299-3301`). Dangruf Wadi hares and an Abyssea pika also list the same item. This farm does not use them.

The six feed rows (`bot_job_data.h:131-142`) each trade one clump. Prog 1 still needs six, prog 6 needs one. That count is the farm goal (`gausebitGoal`, `bot_mission.cpp:5856`).

A bot whose solo high side can reach those flies starts the existing farm runner on them (`startGausebitFarm`, `bot_ai.cpp:8799`). The high side is the same limit the runner already uses, plus 3 (`grassKillable`, `bot_ai.cpp:5642`). A bot who has outleveled the flies still kills them. A bot under that side does not walk in. With nobody to ask, the log is `job quest stopped: gausebit wildgrass is above this level` and `jobNext` is an hour (`holdGrass`, `bot_mission.cpp:5867`). In a party of more than one, the same hour is an ask: the flies are too high, or, if this bot could kill them but must not leave, the crane flies in Meriphataud. A real player's party is not left (`bot_mission.cpp:5978`). A cohort party is not left (`bot_mission.cpp:6045`). A bot-only party that is not a cohort is left so the solo farm can run.

No loaded Crane Fly is the part 1 line, `job quest stopped: no source for item 534`, also one hour, and that early stop still does not drop a nation trip (`bot_mission.cpp:6336-6343`). Region flies whose spawn point is still 0,0 are absent from the farm index until they have spawned, so that hour is what a quiet zone looks like.

A job trip makes `travel()` refuse a farm zone move. The farm clears the trip without `dropTrip`, which would zero `farmItem`, and holds the nation runner on `missionNext` until the farm stops (`releaseGrassTrip`, `bot_mission.cpp:5888`). The runner then walks and hunts. It stops when the bag holds the goal, the bag is nearly full, or the farm clock ends. The feed walk starts after that, so one trip can cover the remaining clumps. The licence walk still reads `jobNext`. Cutscenes 10093 and 601 are unchanged (`bot_mission.cpp:2762-2798`).

## Log lines

One `bots: <name> takes up farm (item 534) at Meriphataud Mountains`, then the farm walk. One `bots: <name> job quest stopped: gausebit wildgrass is above this level` per hour when the flies are loaded and this bot is under them and alone. One `bots: <name> asks the party for gausebit wildgrass` per hour when a party can be asked, either because the flies are too high or because the party is not left. One `bots: <name> job quest stopped: no source for item 534` per hour when no Crane Fly is loaded. No second copy of any of those on the next tick. `bots: <name> job quest wounds feed N` only after the farm has put a clump in the bag and the timer is open. The part 1 lines still hold: no `cutscene 10093 unknown` and no `cutscene 601 unknown` during a job trip.

## Self-review

Bugbot reported one finding on the uncommitted diff. The validator removed it. It said `flies == 0` covers both a bot under the flies and a bot over them, while the party line only talks about flies that are too high. That is not the case. `grassKillable` (`bot_ai.cpp:5648`) refuses a fly only when its minimum level is above the solo high side, or its maximum is more than 3 above that side. Every Crane Fly is 20-21, so `0` is only the bot who cannot reach them. A bot who has outleveled them still gets `1` and farms. The hour and the ask were left as they are.

The part 1 hour still applies to the licence walk, the early stop still does not drop a nation trip, and 10093 and 601 are the same finishes as part 1.

Compile was BUILD OK (26 bot objects) after the farm was moved out of the anonymous namespace and the trip was cleared so the farm can zone.

## Review fixes

Each finding in `REVIEW_FINDINGS.md` is real. A farm or trip that fails with nothing to feed waits an hour. A stop that already holds a clump does not, because that clump is the feed.

The wounds farm still sets `wantedItem` and `wantItem` to 534 while it hunts (`bot_ai.cpp`, `startGausebitFarm`). `stopActivity` (`bot_ai.cpp`) clears both when the farm it is stopping is the one that farm recorded. A craft hunt of the same item is not recorded, so that stop leaves the want. Shops and the activity roll no longer keep hunting 534 after the wounds farm ends.

The feed trades from the inventory. `startGausebitFarm` and `runFarm` used `getItemCount`, which sums the satchel and the safe. The goal checks now use `inventoryQty` (`bot_ai.cpp`), the same inventory the feed and `woundsNeedsGrass` already use. A clump that is only in the satchel or the safe does not count. Nothing moves it. That bot waits the hour, the same as a full bag with nothing to trade.

`startGausebitFarm` returns without starting when `bagNearlyFull` is true (fewer than 5 free slots). `jobUnlock` sets the hour before it would start, and does that before it pauses a nation walk (`bot_mission.cpp`, the early grass block and the later start). A stop for `bag full`, `time`, `no mob`, `zone unloaded`, or `home city` sets `jobNext` an hour ahead only when the inventory holds no clump (`stopActivity`). `have N` does not. A party stop does not. `startGausebitFarm` returning false sets the same hour. The old path set `jobNext` to the 3-minute activity gap, so a full bag or a dry hunt started again on that gap.

`releaseGrassTrip` (`bot_mission.cpp`) calls `endRoute` and clears the trip only when `bot.mission->job` is set. A nation walk and a limit-break trip stay. `missionNext` still holds a new nation walk for one check gap while the farm is up.

A real player's party no longer writes `jobNext`. The licence ask uses `grassAskAt` (`bot_mission.cpp`), one hour, and only when `chocoboWanted` is set and the wounds step still needs a clump. A pool bot who is not after the licence does not ask, and does not push the other unlocks out by an hour. The same clock covers the short grace after the player leaves.

The early grass block runs before the nation-walk pause. Flies that are too high or not loaded call `holdGrass` and return, and that path does not drop a trip. A real player's party, a full bag, and the gap after a farm also return there. A nation walk stays. The later start, which only runs once a job trip is already set, still drops that trip.

An unexpected cutscene 601 is cancelled only when the trip's `expectCsid` is not 601 (`missionFinish`, `bot_mission.cpp`). `routeServiceOption` is read first, so a chocobo hop that reaches `missionFinish` through `talkAt` still finishes with option 0. Any other 601 uses the cancel option. Option 0 on Meuneille confirms the rental. A step that expects 601 uses its own option. 10093 is unchanged.

`stopGrassFarm` calls `stopActivity`. The camp, the supply settle, the bazaar, and the gausebit want all clear with every other activity. The activity gap is the one `stopActivity` already sets.

## Self-review

Bugbot reported one high finding. A dry stop or a full bag set `jobNext` an hour ahead even when the inventory already held a clump. `jobUnlock` reads that hour before it picks the feed, so the trade waited. The hour is now only when that stop left no clump in the inventory. A full bag that already holds one does not wait, and the feed is the next step.

The bot reviewer reported that same hour, and a second one. A cohort bot with no party cleared its job trip so the farm could zone. `cohortErrand` then read as false, and the home-city walk called `stopActivity(..., "home city")` on the same tick, before `runFarm`. The farm started again after the activity gap. `cohortErrand` (`bots.h`) is now also true while the activity is the wounds farm, so both home walks leave it. A stop that still arrives as `home city` with nothing to feed waits the hour.

Compile was BUILD OK (26 bot objects) after those two fixes.

## Review fixes, round 3 (Grok, cut off by the Cursor limit; finished by Claude 2026-11-29)
The wounds grass farm now has one state, one start and one end:
- **The state:** `Bot::woundsFarm` is the per-session marker; the static `grassFarmIds` table is gone.
- **The start:** `startGausebitFarm` ends any running activity first, refuses during a limit-break or subjob trip, and drops a nation or job trip.
- **The end:** `endWoundsFarm` clears the 534 want, the marker and any job trip, and sets the hour. `stopActivity`, `dropFocus`, `dropSide`, `releaseSubjobFarm`, logout, despawn and handoff all call it.
- **The back-off:** every stop that gained no clump takes the hour, except interruptions: a party, a call for help, logout and handoff.

Round-2 findings, as reviewed:
- `onMission`, `limitBreak` and `subjobWalk` return while the farm runs (#1).
- `stopActivity` runs first (#2).
- Every end goes through `endWoundsFarm` (#3).
- All no-clump stops back off (#4).
- The cohort-party hold is in the early block (#5).
- The licence walk has its own clock again (#6).
- `cohortErrand` checks the marker (#7).
- The marker is per session (#8).
- The 10093 and 601 rules check their zones (#9).

Added by Claude:
- `onHourglass` returns while the farm runs, the same gate as missions and limit breaks.
- "call for help" doesn't cost the hour.
- Logging out clears the licence hold (`clearGrassAsk`).

Known leftovers (cleanup only, no behaviour):
- `stopGrassFarm` and `clearGrassAsk` are thin wrappers.
- The party-ask block is copied five times.
- A subjob branch is now unreachable.
