# Job MX notes

Fixes from the 2026-11-27 run with MISSIONS, KEY_BOTS, JP_BOTS, ALLIANCE, and KEY_ALLIANCE on. This tree was not compiled.

`MISSION_CHECK_SECONDS` defaults to 30 (`settings/bots.lua.example:146`, `bots.h:201-207`). `0` is read as 30. It is how often a key bot looks up the next mission step, a farm spawn, or rebuilds the farm index. A trip that is already walking still moves every tick. `MISSIONS` off: `onMission` (`bot_mission.cpp:2299-2305`) drops a trip and returns, so the camp yank and party follow run as they did before. The zone-loop hold and the invite checks stay on. They only change a bot that is zoning five times in half a minute, or an invite of someone who already has a party row.

## 1. Zone ping-pong

Sayomu's Grauberg_[S] ↔ West_Ronfaure loop is two owners of the same bot.

`onMission` returns false for a party member who is not the one talking (`bot_mission.cpp:2395-2410`), and also when the bot is fighting or a real player is in the party. `think` then keeps going (`bot_ai.cpp:7626-7628` only returns when the trip handled the tick). The recruit row still has the camp zone. `think` sends the bot there when the current zone differs (`bot_ai.cpp:7667-7681`, `travel` at `7681`) and returns. On the next tick the bot is in the camp, so that block does not run, and `follow` (`bot_ai.cpp:765`, cross-zone at `798-808`) sends them to the leader. The leader can skip the camp yank because their own `onMission` returned true, so they stay in the mission zone (West Ronfaure) while the member is pulled to the camp (Grauberg_[S]). Those two calls alternate, about once a second in the log.

The earlier Den_of_Rancor → Bastok_Mines → Zeruhn_Mines → Metalworks → Bastok_Mines → Metalworks → Dangruf_Wadi chain is the mission runner, one `travel` per step. It is not two owners fighting. See the travel section.

A bot has one movement owner:

- `follow` returns while this bot's trip is Walk, Farm, or Bcnm (`bot_ai.cpp:772-776`). Follow act still follows the leader. A real player in the party or alliance (`realNear`, `bot_ai.cpp:642`) is not paused.
- After `onMission` returns, `missionHolds` (`bot_ai.cpp:7634-7642`) skips the head-out, the camp-zone `travel` (`7667`), and the wipe/head-out return `travel` (`7757`). It is set when this bot has a trip, or the party leader has a trip that is not Follow. A real player (`hourglassReal`) leaves those blocks as they were.
- `formParties` does not recruit a bot who has a trip (`bot_module.cpp:1734`, seed at `1838`). An invite from another bot is declined while a trip is set (`bot_ai.cpp:7199-7206`). A real player's invite is still accepted. The join-request and the invite queue skip a target who has a trip (`bot_ai.cpp:7347-7355`, `7405-7407`).

Guard, in `travel`, so every caller is covered (`bot_ai.cpp:6310` for a handoff, `6322` for this process). `zoneLoopBlocked` (`bot_ai.cpp:717-762`) records a destination change. Same zone is not counted. More than four destinations in 30 seconds logs `bots: <name> zone loop (<zones>)` once and refuses `travel` for 60 seconds. `follow` stands still for that minute (`bot_ai.cpp:778-784`).

A Bastok 1-1 that zones six times in a few seconds hits this guard on the fifth change. `goTo` waits 30 seconds (`kEventWait`, `bot_mission.cpp:60`) and retries once (`bot_mission.cpp:742-750`). If that retry is still inside the hold it stops the trip with `no path`. The next check is `MISSION_CHECK_SECONDS` later. The guard is a raw count, including a real mission chain.

## 2. How a bot changes zone

`travel` (`bot_ai.cpp:6278-6326`) is an instant move. It writes `loc.p` and `loc.destination` and sets `requestedZoneChange`. It does not path to a zone line, and it does not cast Teleport or board an airship. The comment at `6278-6280` is the same request `setPos` makes: the zone hands the character over on its next tick, and `enterZone` loads them there. A zone on another map process is `queueHandoff` (`6316`) instead of a zone-in on this process.

The mission runner uses that function. `goTo` calls it once, then waits (`bot_mission.cpp:733-740`). `walkZoneIn` calls it for the zone-in cutscene (`bot_mission.cpp:1229`). That is why 1-1 finishes in seconds (Sayomu bastok 0 in 2s, Kazuno windurst 0 in 24s). The travel model is unchanged.

## 3. Re-inviting members

`CParty::AddMember` inserts `accounts_parties` (`src/map/party.cpp:632` in the server tree). The accept packet only checks `PChar->PParty == nullptr` (`src/map/packets/c2s/0x074_group_solicit_res.cpp:115`) and then calls `AddMember`. Zoning destroys the old character. `CParty::PopMember` (`party.cpp:441`) drops the in-memory slot and does not delete the row. `removeCharFromZone` drops the party only on Shutdown, and a zone change is not Shutdown (`bot_module.cpp:2483-2485`). The new character has `PParty == nullptr` until `ReloadParty`. `formParties` treated that as free, and so did the invite in `think` (`PTarget->PParty == nullptr`). The insert then hits `Duplicate entry '<charid>' for key 'PRIMARY'`. Kazuno is 1033, Jijilaru 1011, Katia 1012. Zone flapping makes the null pointer come back every few seconds, which is the 18 errors in 10 minutes.

An invite is not sent when the target is already grouped or mid-zone:

- `charZoning` (`bot_ai.cpp:6340-6342`) is Disappear, Shutdown, `requestedZoneChange`, or no zone. A null pointer is not zoning, so a character on another map can still be invited.
- `groupedWith` (`bot_ai.cpp:6349-6412`) matches the charid against the party and alliance member lists, then `accounts_parties`. Any row for that charid counts, because the primary key is the charid. The query is one per invite, not per candidate.
- The invite queue requires both characters not zoning and `groupedWith` false (`bot_ai.cpp:7405-7407`). A skipped JP invite still clears the queue (`7450-7454`).
- The join request uses the same checks (`bot_ai.cpp:7348-7354`).
- Accepting is skipped while this character is zoning (`bot_ai.cpp:7208-7212`). The invite is not declined, so a real player's invite can land on a later tick.
- `formParties` drops the chosen bot when they have a trip, are zoning, or `groupedWith` the leader (`bot_module.cpp:1819-1822`). The eligible list also skips a trip and `requestedZoneChange` (`1734-1735`).
- An alliance invite skips a leader who is zoning or on a trip (`bot_keyalliance.cpp:466`).

## 4. Tick cost

`onMission` runs from every `think`. A party member's trip used to bypass the idle gate, so every member walked the fact chain every tick. `nextFact` reads char vars (`bot_mission.cpp:246`). A zone change loads a new character and drops that cache, so the ping-pong turned it into a query per bot per tick. `farmIndex` (`bot_ai.cpp:3257`) rebuilt by walking every mob in `g_PZoneList` whenever the zone count changed, which a zone loop does on every tick. That is the 764 ms spike. `ReloadParty` scanning zones on each zone change is the server's cost; stopping the loop removes most of it.

- No trip: `onMission` returns until `MISSION_CHECK_SECONDS` (`bot_mission.cpp:2358-2362`). The old peer bypass is gone, so one member's trip does not pull the others through the chain.
- `nextFact` (`bot_mission.cpp:364`) keeps the last answer per character until the nation, current mission, or status changes, or `checkGap` (`bot_mission.cpp:62-65`) elapses. The hit path does not call `getCharVar`.
- `farmIndex` reuses the built index until `MISSION_CHECK_SECONDS` even if a zone loaded (`bot_ai.cpp:3265-3268`).
- `walkFarm` calls `missionFarmSpot` (`bot_ai.cpp:5319`) at most once per `checkGap` per trip, and again when that mob is down and the gap has elapsed (`bot_mission.cpp:1416-1443`). The walk to the saved spot still happens every tick.

Key alliance is still once per `KEY_ALLIANCE_MINUTES`. The hourglass runner is unchanged.

## Test

`JOB_MX_TEST.json` stays online 15 minutes. Its one `server_log` step waits 900 seconds for `bots: .* zone loop \(` or `Duplicate entry '`. A match is a failure. A timeout means neither line appeared, which is the pass. If the runner treats that timeout as a failure, the check is the same reading of the server log: those two patterns should be absent for the 15 minutes.
