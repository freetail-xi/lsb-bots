# Job PL notes

No new setting. `settings/bots.lua` was not changed. Both fixes are always on. `EVIDENCE.md` is the map log from Cocien in West Ronfaure (2026-11-27). Not compiled here (the manager compiles) and the client was not launched.

## Call for Help

The client `/callforhelp` is `GP_CLI_COMMAND_ACTION` ActionID `Help` (`src/map/packets/c2s/0x01a_action.cpp:331`). When the caller's battle target is a mob that is not already flagged, has the caller on its enmity list, and is not blocked, the server sets the flag and pushes one battle message (`0x01a_action.cpp:340-346`):

- Flag: `CMobEntity::SetCallForHelpFlag` (`src/map/entities/mob_entity.cpp:614`). It sets `EntityFlags::CallForHelp` and clears `m_OwnerID`. `GetCallForHelpFlag` is `:628`.
- Packet: `GP_SERV_COMMAND_BATTLE_MESSAGE` with `xi::MsgBasic::CallForHelp`. Both the caster and the target of that message are the player, not the mob (`0x01a_action.cpp:345`). A failed call is `CannotCallForHelp`, and that packet goes only to the caller (`:350`).
- Delivery: `PushPacket` `CHAR_INRANGE_SELF` falls through to in-range characters. A battle message is not packet `0x028`, so the range is 50 yalms (`src/map/zone_entities.cpp:1567`). Bots are in that character list. `think` pops the list and used to keep only chat, emotes, and party requests, so the message was discarded.
- Claim: `battleutils::ClaimMob` skips every ownership update while the flag is set, including the killing blow (`src/map/utils/battleutils.cpp:4290`). The flag is cleared when the mob disengages (`src/map/ai/controllers/mob_controller.cpp:148`) and when roam picks an idle action (`mob_controller.cpp:1893`).

Even if a bot had aimed at that mob, `combatTarget` (`bot_ai.cpp:492`) drops the focus when `INTERACTIONS` is on and a real player owns the mob or is standing on it. The caller is that player. The flag exists so other people may join; the yield treated it as a claim to leave alone.

Fix:

- `think` reads `GP_SERV_COMMAND_BATTLE_MESSAGE` and, when `MessageNum` is `CallForHelp`, records the caller (`bot_ai.cpp:8065`). Pool characters are ignored. The mob is the caller's battle target if it is flagged, otherwise the nearest flagged mob within 30 yalms (`calledMob`, `bot_ai.cpp:7388`). The first bot in a 5 second burst does that scan; the others only refresh the stamp (`noteHelpCall`, `bot_ai.cpp:7428`).
- `considerHelp` (`bot_ai.cpp:7532`, called at `bot_ai.cpp:8900`) joins when the bot is within 20 yalms of that mob, is not in a real player's party, not in an event or a battlefield, not already engaged on a different living mob, and `CheckMob` is below `IncrediblyTough` (a high-level bot still helps a weak mob; a bot that would be destroyed does not). At most 3 bots per mob. It sets `focusTarget` and logs `bots: <name> answers <player>'s call for help on <mob>` (`bot_ai.cpp:7632`).
- `combatTarget` returns that focus when `GetCallForHelpFlag()` is set, before the yield (`bot_ai.cpp:497`). The existing `fight` / `act` path is the job's normal combat. While `helpMob` is set, errands, head-out, recruit travel, the idle return, and pull do not take the tick (`ownMove`, `bot_ai.cpp:8902`).
- It stops when the mob is dead or the flag clears, or the caller dies, zones, or is more than 40 yalms off the mob and not engaged on it. It then disengages if it was swinging at that mob.
- Loot: helpers are not in the caller's party, so `passLoot` / `passForPlayer` never see the caller. `passHelpLoot` (`bot_ai.cpp:7639`) sends one `GP_CLI_COMMAND_TROPHY_ABSENCE` per tick for the fight and 90 seconds after. `passLoot` will not lot during that window even when `LOOT_AFTER_PASS` is on (`bot_ai.cpp:5850`). `onMission` and `egAct` are skipped for the same window so they cannot lot it either.

## Invited bots did not come

Joining already stopped a solo activity (`bot_ai.cpp`, the "joined a party" block). Several other owners of movement did not stop, and follow could not see a leader who had zoned off this map process.

- `CParty::PopMember` nulls `m_PLeader` when that leader leaves the process (`src/map/party.cpp:456`). `leaderOf` is then null, `hasRealPlayer` is false (the player is not in the local member list), and `withPlayer` never sticks. `follow` is never given the player. After 60 seconds the bot left the party: `bots: <name> leaves the party: leader is on another map` (`bot_ai.cpp:9168`, now skipped while following, `:9155`). The 20 second "player gone" grace could break the party up the same way.
- On the same process, a head-out (`returnUntil` and `headingOut`) is kept when a real player is in the party, and the member branch only follows a leader who is in the camp zone or the bot's zone. A leader in a third zone had the path cleared every tick. A recruit row could still `travel(..., "recruit")` because `company.player` is only set when `ALLIANCE` sees a local real member. A mission trip pauses only when `withRealPlayer` is true; with the leader not in the member list the trip kept owning `travel()`. `bazaarHoldZone` blocks a zone change while prices are still published; `stopActivity` only releases the spot hold.
- `follow` for a loaded leader in another zone calls instant `travel("follow")`. That ignores `MOVE_MISSIONS` (walk zone lines, 60 second stall inside the walker, then the fallback).
- The first tick in an empty zone has `active` false (`bot_module.cpp`, `active` is computed before `think` sets `withPlayer`). The idle return cleared the path and never reached follow.

Fix, once per party id, when the party leader is a real player (`notePlayerFollow`, `bot_ai.cpp:7788`, called at `:8518`):

- The leader is `GetLeader()` when that character is loaded and is not a pool character. When `GetLeader()` is null, the `accounts_parties` row with `PARTY_LEADER` is read (same query shape as `partyLeaderName`) and cached 5 seconds per party id. The `CCharEntity*` is resolved with `GetChar` on that call and is not cached (`playerLeadOf`, `bot_ai.cpp:7700`). A pool character as leader does not take this path.
- That transition drops the mission, hourglass, and Gobbiebag trips (`dropMissionTrip` `bot_mission.cpp:4800`, `dropHourglassErrand` `bot_hourglass.cpp:839`, `dropBagErrand` `bot_bags.cpp:878`), shuts a priced bazaar, clears shop and auction, drops the bot's own recruit row and head-out, and clears stay, follow, assist, orders, and an endgame farm claim. It logs `bots: <name> joins <player> and heads to them (<zone>)` (`bot_ai.cpp:7855`).
- Later in the tick, `walkToRealLeader` (`bot_ai.cpp:7860`, called at `:9532`) follows with the existing `follow()` when the leader is loaded in this zone (a mog house in that zone waits). Another zone uses `routeToZone` when `moveMissionsOn()` is on. `RouteMove::Failed` falls back to `travel("follow")`. `RouteMove::Holding` does not. With the walk switch off, it uses `travel`. An origin position is not a destination. `endRoute` runs on the transition and when a walk has arrived in the leader's zone, not every tick.
- Jipha joined in the same zone and never followed because the worm it was already fighting returned out of `think` first (`EVIDENCE.md`). While `playerFollowParty` is set, that mob is dropped (`bot_ai.cpp:9364`) unless it is under 25% HP or it is the leader's own target. Then the follow runs the same tick.
- While that party id is set, errands, head-out, recruit zoning, the leader-away leave, the zone-loop party drop, the idle return, pull, and a rest or cast while still catching up do not take the tick. A cutscene is closed (battlefield entry still uses `answerEntry`) so a mission event cannot sit on the bot (`bot_ai.cpp:8231`). The player-gone grace does not break the party up while `playerLeadOf` still finds that player (`bot_ai.cpp:8329`).
- It keeps this until the leader is no longer a real player or the bot leaves the party. Then the route is dropped once.

A bot already walking to a real leader does not answer a call for help. A bot that answers one does not lot that kill.

## What the log added

- The yield line `Rosara yields claim with Cocien (combatTarget:530)` is the old `combatTarget` drop. The call-for-help flag now returns that focus before the yield (`bot_ai.cpp:497`), and a bot with no focus still joins from the battle message.
- `keyAllianceTakeLead` ran on an ordinary party because the soak server has `KEY_ALLIANCE` on and the function never checked the cohort. Ririjiru handed Cocien the lead. It now returns immediately unless `botCohort` is Keystone or JP (`bot_keyalliance.cpp:611`).
- Party chat "Are you coming here Jipha?" was `no_action`, then Jipha's reply said it was heading in. `coming here`, `come to me`, and `where are you` are follow lines in `bot_orders.cpp` (with the phrases that were already there). If the model still calls `no_action`, `handleChat` runs that parser anyway (`bot_chat.cpp:1579`). The brain rules say the same (`bot_brain.cpp`).

## Review fixes

The line numbers above are from the first pass. These are the review fixes, at the lines they landed on.

1. **Old target dropped every tick** (`bot_ai.cpp:9362`). Joining records the mob the bot is already swinging at (`playerFollowDrop`, `bots.h:836`, set in `notePlayerFollow` at `bot_ai.cpp:7945`). That id is disengaged once (`bot_ai.cpp:9501`), unless it is the loaded leader's target or it is under 25% and the bot is on it. The flag is then cleared, including when the bot leaves that party (`bot_ai.cpp:7891`). A later mob that is hitting the bot or the party, and a target from `assistId`, stay on the normal `combatTarget` path. A caster leader who never engages, and a leader who is not loaded on this process, no longer make the bot drop those fights.

2. **Orders lost while walking to a real leader** (`bot_ai.cpp:9530`). `walkToRealLeader` (`bot_ai.cpp:7970`) now does what the old follow tail did. `bot.stay` stands. `followId` uses that partner as the guide (`followOrDynamis`). A camp spot holds the spread instead of trailing the leader. A guide in classic Dynamis is the markings walk, not `travel`. The cross-zone walk to the real leader is unchanged after those.

3. **Help pass emptied the bot's own pool** (`bot_ai.cpp:7696`). `noteHelpKill` (`bot_ai.cpp:5788`) stores the pool as it was when the bot answered, plus that mob's drop list and seals. `passHelpLoot` (`bot_ai.cpp:7732`) runs only while `bots.LOOT_PASS` is on, and only for a slot that appeared after that snapshot and is one of those items. With no drop list, the only slots it will pass are new ones in the caller's pool. It no longer returns before `passForPlayer` / `passLoot` (`bot_ai.cpp:9044`). `LOOT_AFTER_PASS` still lots a slot the real players passed, except a help-mob drop (`bot_ai.cpp:5937`). The record is dropped when the 90 second window ends (`bot_ai.cpp:7629`).

4. **Loot window owned the tick** (`bot_ai.cpp:8900`). `ownMove` is false only for `playerFollowParty` or `helpMob` (`bot_ai.cpp:9037`). After the fight, errands, the idle gate, and the rest of the routine run again. The window is only the pass above.

5. **Negated or casual lines became follow** (`bot_chat.cpp:1579`, `bot_orders.cpp:182`). The `no_action` fallback no longer treats bare `follow` or `come on` as an order (`bot_chat.cpp:1580`). `followLineNegated` (`bots.h:1066`) skips `don't`, `dont`, `do not`, `stop`, and `not`. `whereAreYouFrom` (`bots.h:1072`) keeps `where are you` and rejects `where are you from`. `planOrder` uses the same two checks (`bot_orders.cpp:183`), so "don't follow me" is not a follow there either. A direct `follow` or `come on`, with no negation, is still a follow from `planOrder`.

6. **Real leader closed a gather cutscene with option 0** (`bot_ai.cpp:8228`). `hourglassFinish`, `missionFinish`, `bagFinish`, and `finishGather` run before the leftover close (`bot_ai.cpp:8374`). A gather trade still counts the yield. A battlefield menu still uses `answerEntry`, then option 0 for an event those four did not claim.

7. **Zone loop held followers for 30 minutes** (`bot_ai.cpp:9081`). A follower clears `zoneLoopDrop` and shortens `zoneAvoidUntil` to 60 seconds, which is the loop block `zoneLoopBlocked` already started (`bot_ai.cpp:9215`). It does not call `holdZoneTravel` for 30 minutes. If the leader is in another zone, `releaseZoneTravel` drops a hold that is already set (`bot_ai.cpp:9221`). The same release runs before a cross-zone walk to that leader (`bot_ai.cpp:8045`), so `travel` can leave. The 60 second block inside `travel` still stops a tight loop.

8. **Help left a shop or auction route up** (`bot_ai.cpp:7625`). Answering calls `stopShopTrip` (`bot_shop.cpp:951`), which ends the vendor event, clears the shop container and the guild npc, and drops the trip. `stopAuctionTrip` (`bot_auction.cpp:1495`) sends delivery `PostClose` or clears an auction container, and drops a trip that is not an activity. `stopActivity` still logs and clears an auction activity. `endRoute` (`bot_ai.cpp:7718`) drops `gWalks`, so `routeActive` is false.

9. **Ordinary bots no longer swallowed `lead` in a cohort party** (`bot_keyalliance.cpp:611`). A cohort-0 bot in a party whose leader is a Keystone or JP pool character returns true and does not send `0x077` (`bot_keyalliance.cpp:627`). The cohort leader still hands the lead. An ordinary party does not swallow the line.
