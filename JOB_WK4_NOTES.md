# Job WK4 notes

Worktree only. Not compiled. The game client was not launched. `settings/bots.lua` was not edited. Nothing was committed.

`SOLO_BELOW` defaults to 10 (`settings/bots.lua.example:42`). `MOVE_FALLBACK_SECONDS` defaults to 60. Login placement is unchanged: a new character still starts in its home nation's starter zone (`bot_module.cpp:1174`).

## 1. Shop and starter zone loops, including across nations

Mirissa (Windurst Waters ↔ West Sarutabaruta), Celette (Northern San d'Oria ↔ East Ronfaure), Mamaji (Bastok Markets ↔ North/South Gustaberg), and Maelyn (Port Windurst ↔ Gustaberg) are the same pair of callers as the WK2 shop loop, now with `starter` on the other side. The later soak is the same pair across nations: Stanley (Windurst Woods ↔ East Ronfaure), Lynia (Windurst Waters ↔ East Ronfaure), Dunstan (Lower Jeuno ↔ East Ronfaure).

**Cause.** `reviewJob` sets `toStarter` once per town stay while a support job is under `SOLO_BELOW` and the bot is not already in a starting area (`bot_gear.cpp:1659`). Leaving town clears `jobRolledTown`, so the next town entry sets the flag again. The tick then calls `travel(..., "starter")` with `profile.nation` (`bot_module.cpp` before this change), which is the home nation's field: East Ronfaure for a San d'Orian, even when the bot is shopping in Windurst or standing in Jeuno. `shopSellIfNeeded` still starts a sell trip to the first home-nation vendor (`bot_shop.cpp:1020`). WK2 stopped that only while the activity was already Solo, Seeking, Farm, or Gather. A bot under level 10 has no such activity yet, so the shop trip and the starter trip zone on successive ticks. Five destinations in 30 seconds is the zone-loop line.

**Fix.** An errand owns movement until the trip ends, and for a minute after one group changes zone the other group does not zone the opposite way. Same-zone moves are not held. Mission, hourglass, bag, follow, camp, home, balance, and dynamis are not in either group.

- `errandBusy` (`bot_ai.cpp:92`) is a shop, fish, craft, gather, bazaar, or auction trip.
- `moveGroup` (`bot_ai.cpp:105`) puts `shop`, `fish`, `craft`, `auction`, and `bazaar` in the errand group, and `starter`, `solo`, `seeking`, `farm`, `gather`, `prey`, `roam`, and `recruit` in the activity group.
- `travel()` records the group on a real zone change and returns without moving when the other group moved this bot in the last minute (`bot_ai.cpp:6682` and `:6700`).
- `goToSpot` does not zone while an errand is set, and waits out that minute (`bot_ai.cpp:3760`).
- Prey and roam drop or delay the cross-zone step instead of zoning (`bot_ai.cpp:2351`, `:2410`, `:4089`, `:4142`). Recruit skips the tick and keeps the recruit (`bot_ai.cpp:8650`).
- The starter flag is kept while an errand is set or the minute has not elapsed, so a refused `travel()` does not lose it (`bot_module.cpp:1049`). The destination is `regionNation` of the current zone (`bot_world.cpp:208`, called at `bot_module.cpp:1055`): San d'Oria and Ronfaure, Bastok and Gustaberg, Windurst and Sarutabaruta, including the cities and the fields `neighborZones` lists for them. Jeuno and its fields are unset, so a bot there is not sent home. `startSolo` and `runSolo` use the same nation (`bot_ai.cpp:4532`, `:4202`). Prey and roam use it for the other half of the pair they are already standing in (`bot_ai.cpp:2387`, `:4124`).
- A bot under `SOLO_BELOW`, and a Solo, Seeking, Farm, or Gather bot, does not start a sell trip in another zone (`bot_shop.cpp:1053`). A vendor in the current zone still can.

After the errand ends, the activity walks to its spot once. The shop trip is not rebuilt across a zone line, so the field does not bounce back to the city inside the minute.

## 2. `no path` fallbacks at 0 seconds

Asuna (South Gustaberg → Dangruf Wadi) and Hanata (Mamook → Wajaom Woodlands) logged `walk fallback instant ... (no path, 0s)`.

**Cause.** Both directions are already in the zone lines. South Gustaberg `z2z8` (`south_gustaberg/zone.yaml:37`) lands on Dangruf Wadi `z5b0` (`dangruf_wadi/zone.yaml:11`), about 4 yalms apart. Mamook has three lines to Wajaom Woodlands and Wajaom has three back. `lineStandPoint` (`bot_route.cpp:2823`) judges a stand from the bot's floor. Failing that from across the zone, or from the cliff at the Gustaberg origin, set `meshOk` false on the first tick. `stallSeconds` is 0 because the progress clock was never started, and `doFallback` hopped immediately. Nothing was missing from the line table, so no line was added. The server tree is read only.

**Fix.** While the bot is still outside the 40 yalm cross, a failed stand is not `no path`. The walker moves toward the line (`bot_route.cpp:3344`). The cross at 40 yalms is unchanged. If that walk makes no ground for `MOVE_FALLBACK_SECONDS`, the instant hop still runs, with reason `no path`. A stand that fails from inside the cross is the same hop.

That hop is the data gap. `noteWalkGap` (`bot_route.cpp:2473`) counts `no path` and `no zone line` only, and logs `bots: walk data gap <from> -> <to> (<reason>)` once per pair per hour (`bot_route.cpp:2492`). `think()` calls `noteGapCensus` (`bot_ai.cpp:7661`, `bot_route.cpp:2976`). The first call arms the hour and prints nothing. After that, once an hour, the top 10 pairs print as `bots: walk data gaps: <from> -> <to> <count>, ...`, or `bots: walk data gaps: none`, and the counts reset. The once-per-pair log is not reset with the counts.

## 3. Pso'Xja and The Shrouded Maw

Lulururu logged `zone loop (Pso'Xja, The Shrouded Maw, Pso'Xja)` with no callers. That line is `zoneLoopBlocked` in the walker (`bot_route.cpp:933`), from `tryCross`, not `travel()`.

**Cause.** `zi9g` (`psoxja/zone.yaml:115`) lands at `[-300, -1.5, -219.928]`. The return line `z0a0` (`the_shrouded_maw/zone.yaml:10`) starts at `[-300, -4.075, -215.250]`, about 5 yalms away. `zi9i` and `z0a2` are the same shape. The real trigger is about 1 by 4 yalms. The bot crosses at 40 (`kLineRange`, `bot_route.cpp:65`), so the landing is inside the return line. The search settles a zone, so one plan cannot contain Pso'Xja → Maw → Pso'Xja. The next plan starts on the landing, `via` of the start is -1, and the nearest exit is the door under the bot's feet. `tryCross` takes it. South Gustaberg `z2z8` and Dangruf `z5b0` are the same pair of doors. The zone scripts do not bounce the player. Same-zone elevators inside Pso'Xja are not loaded (`loadZone` skips a line whose destination is the current zone) and do not hit this log, because it is a zone change.

**Fix.** Two lines are a pair when each one's landing is within 40 yalms flat of the other's origin (`pairedDoor`, `bot_route.cpp:633`). The search skips that return, including at the start node, where the line just crossed is `m_PrevZonelineID` (`bot_route.cpp:778`). `nearestExit` uses the paired door only when it is the only candidate (`bot_route.cpp:2880`). The walker does not cross a pair it is standing on until the bot has been outside 40 yalms of that origin once (`bot_route.cpp:3252`). It steps back. If it cannot walk clear before the fallback interval, and there is no other line, it crosses rather than hopping onto the opposite door and bouncing. `tryCross` already saves the line id, so the next plan sees it.

## 4. Mission trips that walk and never arrive

An hour with walking on started 25 mission trips, accepted none, and completed none. 5 stopped (4 `no path`, 1 `event not started`) and 58 walks fell back. Rupert, Elelle, Desiree, and Godfrey at 17:43 are the walk-to-NPC trips.

**Cause.** `routeToZone` reports arrival as soon as the bot is in the goal zone (`bot_route.cpp:3066`) and drops the walk, including when the bot is still on the zone line. `goTo` then `walkTo`s the NPC (`bot_mission.cpp:1232`). `guardWalk` sets `blocked` on that stand (`bot_move.cpp:493`). `abandonStuck` runs in `think` before the mission step (`bot_ai.cpp:8436`, `onMission` at `bot_ai.cpp:8585`) and calls `takeStuck` even when the bot has no errand (`bot_ai.cpp:6906`). A mission trip is not an errand, so the function returns at `bot_ai.cpp:6923` and leaves `blocked` set. The next `walkTo` to that point returns immediately (`bot_move.cpp:462`). The trip stays started. The talk never runs.

**Fix.** Only while `MOVE_MISSIONS` is on and `MOVE_FALLBACK_SECONDS` is greater than 0. In the goal zone, short of the NPC, `goTo` remembers the distance (`bot_mission.cpp:1196`). A 5 yalm gain resets the clock, once a second. If `walkBlocked` is already set for that stand (`bot_move.cpp:413`), or the clock runs out, one `travel()` to the NPC position runs (`bot_mission.cpp:1224`). Same zone is allowed: `travel()` places the bot and sets the zone change. A refused travel does not set the hop, so the next tick can try again. A travel that was accepted does not repeat. Reaching the NPC clears the clock.

## 5. Who the zone loop drops

The 60 second hold is unchanged. Five destinations in 30 seconds still log `bots: <name> zone loop (<zones>) <callers>` once and refuse `travel()` for 60 seconds (`bot_ai.cpp:1116` and `:1120`). `follow()` stands still for that minute (`bot_ai.cpp:1137`). The route walker's own hold is a different guard and does not name callers. It was left as it is.

**Cause.** `noteZoneLoop` used to set the drop on that first log, for every bot that was not Keystone, Yamato, or Famiglia. A one-off pair of goals then left or disbanded the party and refused every `travel()` for 30 minutes.

**Fix.** The drop runs on the second logged loop within 30 minutes, and only when no real player is in the party or alliance (`noteZoneLoop`, `bot_ai.cpp:993`). The first loop only holds for 60 seconds.

- A real player in the party or its alliance is `realNear` (`bot_ai.cpp:740`). `withPlayer` still counts for the short gap while that player is zoning and missing from the member list, and only while the party still exists (`withRealPlayer`, `bot_ai.cpp:950`). That bot is not dropped. After the 60 seconds, `follow()` runs as it did.
- Two loops within 10 minutes while that bot is following (`followingRealPlayer`, `bot_ai.cpp:967`) set a second hold (`zoneFollowOnly`, `bot_ai.cpp:803`). For 30 minutes `travel()` accepts `follow` and refuses every other caller (`bot_ai.cpp:6825`). The line is `bots: <name> follows the leader only for 30 minutes`. A member counts: the leader they follow may be a bot, and the real player is in the party. A party leader counts only when `follow()` is already chasing the alliance's main leader. `stay` does not count. Both loops have to be in that state. A later pair inside the 10 minutes starts the 30 minutes again.
- Keystone, Yamato, and Famiglia keep the exemption they already had (`keyBot`, `jpBot`, `windyBot` at `bot_ai.cpp:942` and again in `dropZoneLoop` at `:7631`). There is no Jeuno cohort flag in this tree (`bots.h:455` is 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia), so no fourth exemption was added. A cohort bot gets the 60 second hold, never the party drop, and the same follow-only rule when it is following with a real player.
- The drop itself is the one already there: leave or disband, end the recruit when this bot leads, clear the camp and the head-out, remember that leader and camp for 30 minutes, and refuse every `travel()` for those 30 minutes (`dropZoneLoop`, `bot_ai.cpp:7628`, `holdZoneTravel` at `:7665`). The line is still `bots: <name> drops the zone loop for 30 minutes`.

Each fresh loop adds its callers to an in-memory count. The names are sorted, so `shop, starter` and `starter, shop` are one pair (`bot_ai.cpp:1105`). `think()` calls `noteLoopCensus` (`bot_ai.cpp:7854`). The first call arms the hour and prints nothing. After that, once an hour, the top 5 print as `bots: zone loops: (shop, starter) 14, (craft, starter) 2`, or `bots: zone loops: none`, and the counts reset.

## Review fixes

- `bot_ai.cpp:6886` fixed: `travel()` returns on `moveSwapHeld` before `zoneLoopBlocked` in both branches, so a refused errand or activity swap is not counted as a hop.
- `bot_shop.cpp:1054` fixed: a cross-zone sell is cancelled only while a Solo, Seeking, Farm, or Gather spot is set, or `toStarter` is still pending, and that cancel waits 3 minutes (`shopCrossAfter`) before looking again.
- `bot_route.cpp:782` fixed: the return door is skipped only while the bot is still on that landing (8 yalms, not the 40-yalm cross), and never when that edge is the goal or the only usable exit. A sub-yalm test would also drop Pso'Xja: those landings sit about 5 yalms off the return origin, the same as a normal gate.
- `bot_route.cpp:891` fixed: walked lines and warps call `walkZoneHeld`, which uses `travel()`'s loop counter, caller census, and `noteZoneLoop`, and refuses the cross during the 30-minute drop or the follow-only hold unless the trip is `follow`.
- `bot_mission.cpp:1223` fixed: the in-zone hop is marked after every `travel()` attempt, and a refused one falls through to `walkTo`.
- `bot_route.cpp:3346` fixed: with `MOVE_FALLBACK` at 0, a failed stand far from the line takes the old `takeNextLine` / replan path instead of walking toward it with no stall clock.
- `bot_route.cpp:3350` fixed: that approach stall is recorded as `no progress`, so the gap census does not count it.
- `bot_route.cpp:2561` fixed: the rest-of-trip instant calls `noteWalkGap` once for the current zone and the goal, including when the goal spot is missing.
- `bot_mission.cpp:1203` fixed: the in-zone walk clock stores the NPC stand and resets, including `walkHop`, when that stand moves by more than a yalm in the same zone.
- `bot_ai.cpp:4742` fixed: `startSolo`, `runSolo`, and the starter trip use `starterNation`, which is `regionNation` or the home nation when the zone is Jeuno or anywhere else.
