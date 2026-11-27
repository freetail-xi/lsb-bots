# Job KA notes

`bots.KEY_ALLIANCE` defaults to false. It also needs `ALLIANCE`, and `KEY_BOTS` or `JP_BOTS` for that cohort (`bots.h:135-137`, `keyAllianceOn`). While that is false, `keyAllianceTick` returns immediately and every hook below is a no-op. `settings/bots.lua` was not edited. This tree was not compiled.

## What changed

`settings/bots.lua.example:136-138` adds `KEY_ALLIANCE = false`, `KEY_ALLIANCE_MINUTES = 5`, and `KEY_ALLIANCE_IDLE_MINUTES = 30`, each with one comment. `bots.h:141-149` reads the two timers with `settingOr`. `0` minutes is treated as `1` so a check does not run every tick (`bot_keyalliance.cpp:528`). Idle `0` does not break an alliance on the clock (`bot_keyalliance.cpp:370`).

`bots.h:815` declares `sendAllianceInvite`. `bots.h:1108-1112` declares `hasPrismaticHourglass`, `keyAllianceTick`, `keyAllianceGather`, `keyAllianceAccepts`, and `keyAllianceTakeLead`. The new file is `bot_keyalliance.cpp`. The module cmake glob already picks up `*.cpp`, so no cmake edit.

`bot_keyalliance.cpp`

- `39-48` Sky seals `1404-1407` and stones `1418-1425`, counted only while `SKY` is on. `48` Sea virtues `1847-1849`, counted only while `SEA` is on.
- `71-85` an event zone is Hall of the Gods, Ru'Aun Gardens, Shrine of Ru'Avitau, Al'Taieu, Grand Palace of Hu'Xzoi, Garden of Ru'Hmet, or any Dynamis zone (`dynamisZone`).
- `87-102` `holdsAny` uses `charutils::getItemCount`.
- `115-153` `entryHolder`. Prismatic Hourglass wins while `DYNAMIS` is on (`hasPrismaticHourglass`, `552-556`, key item `PrismaticHourglass`). Otherwise a Sky item, otherwise a Sea item. Lowest character id wins. Nobody holding one means no alliance.
- `196-217` a candidate is in reach when it is in the same zone, or in a city this process can zone to (`ZoneType::City`). A split process also needs `zonePort` when the city is not local. No zone scan beyond bots already online.
- `221-230` `handPartyLead` sends `0x077`. See the packet section below.
- `241-284` one walk of that alliance's `partyList` for a real player, an event zone, a Dynamis zone, or the Dynamis status.
- `286-298` `dissolve` logs `bots: <cohort> alliance <id> ends` and calls `leaveAlliance` on each bot party leader. It does not call `leaveOrBreakUp(true)`. That function sends `0x06F` Kind Alliance and then `0x070` Kind Party (`bot_ai.cpp:318` and `sendAllianceLeave` at `308-313`), which disbands the party. `leaveAlliance` (`bot_ai.cpp:6195-6202`) sends only the alliance leave, so `formParties` parties stay.
- `301-379` `endRuns`. Only an alliance whose main-party leader is a pool character of this cohort. A real player refreshes the idle clock and the alliance stays. It ends when this alliance had seen a Dynamis zone or the Dynamis status and now nobody is in a Dynamis zone and nobody has the status, or when `KEY_ALLIANCE_IDLE_MINUTES` pass with no event zone entered. Sky and Sea have no status end: once an event zone was entered, the idle clock does not fire, and leaving Sky or Sea does not dissolve.
- `382-403` `otherCohortReady` is a 5+ all-bot party of the other cohort, anywhere those bots are online.
- `405-519` `formAlliance`. A real player who already leads the holder's party keeps the lead. A bot leader who is not the holder is handed the lead; if `GetLeader()` is still not the holder, invites wait for the next interval. Invites go out only when the holder is not allied, or leads the main party. Room is `min(2, 3 - partyList size)`. Candidates are the same cohort, party leaders, not allied, no pending invite, no real player, at least 5 player characters, and in reach, lowest character id first. `ActIndex` is `0` in another zone so `0x06E` resolves the character by id. One line per check: `bots: keystone alliance <name> invites A and B, skips the other cohort`, or `with N parties`, or `bots: keystone alliance leader <name>` when there is nothing else to say. Cohort words are `keystone` and `yamato` (`67-68`).
- `521-548` one pass per cohort. The first check runs on the first tick (`clock.next` starts unset), then every `KEY_ALLIANCE_MINUTES`. No holder logs `bots: <cohort> alliance waits (no entry item)` once per hour. A dissolve this pass does not form again until the next interval.
- `558-571` `keyAllianceTick` runs cohort 1 when `KEY_BOTS` is on and cohort 2 when `JP_BOTS` is on.
- `574-592` `keyAllianceGather` is true when this bot is in an alliance whose main-party leader is a same-cohort pool bot.
- `594-602` `keyAllianceAccepts` is the same cohort while the switch is on.
- `604-632` party chat `lead` or `leader` from a real player in this bot's party. Every bot in that party swallows the line. Only the party leader sends `0x077`. Log: `bots: <bot> hands the lead to <player>`.

`bot_ai.cpp`

- `292-306` `solicit` is the old party invite with a `Kind` argument. `invite` still sends Kind Party. `sendAllianceInvite` (`6205-6208`) sends Kind Alliance through the same function.
- `4857` `dynaByEntry` is the markings row for the city the bot is already standing in.
- `4912-4951` `approachDynamis`. A leader who is already inside still uses `dynaByInside`. The key-alliance leader, calling this on itself while standing in an entry city, uses `dynaByEntry`. `realInside` is the old "a real member is already in this Dynamis" bit. `keyRun` is `KEY_ALLIANCE`, no real player in the alliance, and either this bot is the leader or the guide is already inside. Neither one clears the path and returns, which is the old behaviour when the key is off. The hourglass check and `bots: <name> waits outside Dynamis (no hourglass)` are unchanged.
- `6318-6321` `keyAllianceTakeLead` runs before the Japanese gate, so a JP member does not answer `jp only` to those two words.
- `6609` `keyGather` once per think, after `lookAlliance`.
- `6894-6911` an alliance invite from a pool character is declined unless `keyAllianceAccepts`. Log: `bots: <name> declines <inviter>'s alliance`, or `declines an alliance invite` when that character is not on this process. A real player's invite does not take this branch.
- `6927` and `6985-6989` the existing accept still waits out a cast and calls `allianceTrustsClear` before `acceptInvite`.
- `7016-7046` a real player's join request into an allied party is not refused for `PARTY_LEVEL_SPREAD` while `KEY_ALLIANCE` is on (`raidSpot`). The kick is still `spareBot` and the log is still `bots: <leader> makes room for <player>`, and only when the party is full. The Japanese gate still runs first, so a player who has not asked in Japanese does not enter a JP party this way. With the key off, `raidSpot` is false and the band is the old one. Keystone parties are level 75. Ddd is level 99, so without this the existing `inBand` check never reached make-room.
- `7112-7116` a party leader follows the main-party leader when `company.player` or `keyGather`.
- `7214` a head-out is dropped for `keyGather` as well as for a real player's alliance.
- `7226`, `7250`, `7313`, `7437`, `7629`, `7674`, `7682` camp, recruit travel, the idle return, pull, the gather camp, `autoCamp`, and hunt stay off while `keyGather`. The idle return is what used to stop a party with no real player in the zone.
- `7647-7664` that party leader follows the main leader (`followOrDynamis`) instead of holding camp.
- `7667-7672` the main-party leader, with the hourglass, not already inside Dynamis, and with no real player in the alliance, calls `approachDynamis` on itself. No new destination: if this zone is not an entry city, `dynaByEntry` is null and the call returns.

`bot_module.cpp`

- `709-713` `OnIncomingPacket`, after the real-player make-room return and before the rewrite to Kind Party. A pool character's alliance invite to an unallied endgame party leader stays an alliance invite while `KEY_ALLIANCE` is on. `think` accepts it only for the same cohort.
- `967-968` `keyAllianceTick` once per tick, after `setLootBots` and before the think loop, so `InvitePending` is set before the invitee's think.

## Leader-change packet

The client packet is `GP_CLI_COMMAND_GROUP_CHANGE2` (`0x077`). The bot sends it from `bot_keyalliance.cpp:221-230`: `Kind` Party (`0`), `ChangeKind` SetPartyLeader (`0`), `sName` the new leader's name, from the current party leader.

The server requires the sender to be the party leader in `src/map/packets/c2s/0x077_group_change2.cpp:51-59` (`isPartyLeader`). `process` at `87-90` calls `AssignPartyRole`, which calls `CParty::SetLeader` at `src/map/party.cpp:1042`. When this party is the alliance's main party (`m_AllianceID == m_PartyID`), `SetLeader` also moves the alliance id (`1063-1066`) and sets `ALLIANCE_LEADER | PARTY_LEADER`. `send()` dispatches the packet before it returns, so `GetLeader()` is the holder before the invites go out. If the handler does not change the leader, the next interval tries again.

The same packet is used when a real player says `lead` or `leader` in party chat (`bot_keyalliance.cpp:627-629`).

## Key off

`keyAllianceOn()` is false, so the tick returns, `keyGather` is false, `keyRun` is false, `raidSpot` is false, and `keyAllianceTakeLead` returns false. `approachDynamis` does not use `dynaByEntry` and still requires a real member already inside. `OnIncomingPacket` does not take the new return, so a bot-to-bot alliance invite is rewritten to a party invite and the bot leaves its party, as before. A real player's alliance invite still takes the existing make-room path. A non-endgame bot still declines an alliance invite with `isn't a key bot` before the new cohort check (`bot_ai.cpp:6852`). Follow, camp, pull, hunt, Dynamis entry, parties, and the level band are the previous code.

## What could not be confirmed

This worktree cannot compile. The manager compiles it.

`SetLeader` looks the new leader up by `chars.charname` in `accounts_sessions` (`party.cpp:1048`). That is assumed to match `Bot::name`. It was not checked against a live database.

`/partyrequestcmd` is the client command named on `0x11C` (`src/map/packets/c2s/0x11c_party_request.h:33`, autotranslate `0x02020DBF`). It was not confirmed that the tester's client sends that packet after `/target`, or that the target id is filled when Ddd and the bot are in different zones. The join request is delivered to the bot as `GP_SERV_COMMAND_PARTYREQ`, which `think` already reads.

`partyList` on this process does not include parties that live on another map process. That is the same limit as AL. Client cutscene movement was not confirmed, the same limit as DY. This job does not give anyone an hourglass; a GM key item is what `hasPrismaticHourglass` sees.

`getItemCount` is the existing container walk. A null storage is not specially guarded.

`dissolveAlliance(true)` only sends IPC (`alliance.cpp`). `leaveAlliance` on each leader in the same tick does not delete the alliance object. That was read, not run.
