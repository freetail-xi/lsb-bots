# Job PX2 notes

The worktree was `origin/freetail` (a short `bot_ai.cpp` that does not contain these paths). It was reset to `b563abb` ("Job WS"), which is the committed module the line numbers below belong to. `JOB_PX2.md` was untracked and was kept. Nothing was committed.

Cause lines are that tree, before these edits. PF's uncommitted `walkToRealLeader` (instant travel after 60 seconds) was not copied. A zone line is still `routeToZone`. `travel()` runs only when the pair has no zone line.

## PA-4: a bot leaves a real player's party on its own

**Cause.** Three paths never looked at a real member.

- Out of band: `bot_ai.cpp:14087`. The outlier calls `leaveParty` at `14144` and says "out of the level range". Real players are not measured, but they do not stop the leave.
- Short recruit: `bot_module.cpp:3025`. After `PARTY_RECRUIT_MINUTES` with no camp, `disbandParty` at `3032`.
- Split server: `bot_ai.cpp:15185`. `playerFollowParty == 0` and the bot leader is not on this process. The leave is logged at `15214`. A real member does not set `playerFollowParty`. `leaderUnreachable` (`bot_ai.cpp:1680`) already returns when `poolParty` is false, so that path was left alone.

**Change.** `partyHasRealPlayer` is true when this party or its alliance has a real player. `withPlayer` is also true, so the short gap while that player is zoning does not count as gone. All three paths then call `notePartyKeeps` once per party id and reason: `bots: <leader>'s party keeps <player> (out of band|short|leader on another map)`. The outlier stays and does not say "out of the level range". The short party falls through and keeps recruiting. The member whose bot leader is on another map does not start the 60 second leave. The disband guard is the only edit in `formParties`.

**Test.** `PA_PLANS/no-self-leave.json`, unchanged. It watches the first minute (`on_fail: continue` on the keeps line). The 20 minute watch is manual: the log has the keeps line and the player is still in the party.

## PA-9: "follow me" does not cross a zone when a bot leads

**Cause.** `playerLeadOf` (`bot_ai.cpp:12926`) is empty when this bot leads, so `notePlayerFollow` returns at `13031` and never sets `playerFollowParty`. The zone-line walk is `walkToRealLeader` (`13108`), called only when `playerFollowParty != 0` (`15888`). A follow order sets `followId` and breaks camp (`bot_combat.cpp:3936`). Same zone, `campSpot` was preferred inside the walker (`13126`, `stepNearCamp` then return) and the city recruit spot (`holdGather`) runs before the ordinary follow.

The same walker returned with no log for a camp (`13126`), a dead, mog-house, or not-ready leader (`13156`), and zone id 0 (`13170`).

**Change.** A follow order whose subject is a real party member calls the same walker (`walkTowardReal`, `campYields` false). A camp spot does not override it, and `think` returns into that walk before `holdGather`. The 60 second stall is `holdLeader`. `poolParty` is false while a real player is in the party, so the stall does not leave. `failRoute` still logs `bots: <bot> route failed`. Stay sets `followId` to 0, which stops the walk. `playerFollowParty` is not set, so this does not redo PF.

The player-leader path logs once and does not treat the old silent returns as arrival: camp falls through into the walk (`bots: <bot> follow skips camp for <player>`), dead or mog house or bad status waits (`follow waits`), zone id 0 retries (`follow has no zone`). Dead does not start a second walk. `isDead()` is only called when `PAI` is set.

**Test.** `PA_PLANS/follow-member.json`, unchanged. Bot leads in Southern San d'Oria, the player is in West Ronfaure, `/p follow me`, the bot is within 15 yalms inside 360 seconds. A city camp marker does not turn them around.

## PA-10: the player cannot take the lead

**Cause.** `keyAllianceTakeLead` (`bot_keyalliance.cpp:679`) returned immediately when `KEY_ALLIANCE` was off. With the switch on, a cohort-0 bot returned at `702` without sending. `handPartyLead` (`254`) is the `0x077`. `think` calls this before the Japanese gate, so a true return swallows the line.

**Change.** Party or NS party chat, "lead", "leader", or "make me leader", from a real member. The switch is not required. The bot leader sends `0x077` and logs `bots: <leader> hands the lead to <player>`. Any other bot in the party returns true and does not send. A speaker who is not in the party gets one line from the leader (or the lowest pool-bot id): "only a member of this party can take the lead". A real player who already leads is left in place. A pool bot's own "lead" is not this request. `formAlliance` is untouched.

`0x077` validate is `blockedBy(InEvent)`. A leader who is in a cutscene, zoning, or `Disappear` stores the player id and does not log. `deliverLeadHandoff` sends and logs on the first later tick that is not one of those. One bot stores it, because only the leader does.

**Test.** `PA_PLANS/take-lead.json`, unchanged. The expect line is `bots: .+ hands the lead to {me}`.

## PA-13: an alliance invite steals one bot

**Cause.** `bot_module.cpp:1228` rewrote every alliance solicit that was not a key-bot decline, a real-side alliance accept, or a key-alliance accept. Kind became Party, then `leaveParty` at `1240` when the bot was already in a different party. The accept chain treated any pending invite with no party as a party accept, so the rewritten invite landed.

**Change.** When `ALLIANCE` is off, the hook returns without rewriting and without `leaveParty`. `think` declines once, before a town shop can return: `bots: <bot> declines <player>'s alliance invite`, and `declineInvite` sends `0x074`. The bot stays in its party. A key bot who is not endgame still takes the later "isn't a key bot" decline. When `ALLIANCE` is on, the old rewrite and the old accept stay. A party invite is unchanged. The accept condition no longer treats `PartyKind::Alliance` as a party accept unless `ALLIANCE` is on and this bot leads a party that is not yet in an alliance.

**Test.** No plan. The runner cannot send an alliance solicit. Manual: `ALLIANCE` off, alliance-invite a bot who leads a party. The bot declines, stays leader, and nobody new is in the player's party.

## PA-15: an invite that is never answered

**Cause.** `think` returned with `InvitePending` still set while zoning or `Disappear` (`bot_ai.cpp:13669`), charmed or `PAI` null (the next return), dead (the return before `13835`), `routeRideHold` (`13835`), any other cutscene (that block returns), or not `loginSettled` (`13884`). Nothing timed the invite. A weapon wait (`14470`) held a real player's party invite for two minutes with no log, then accepted.

**Change.** `noteStaleInvite` starts a clock for a real player's invite. Bot-to-bot invites are unchanged. After 30 seconds, if this tick still cannot accept, it logs once `bots: <bot> declines <player>'s invite: <why>` with why of zoning, charmed, logging in, cutscene, or dead, and calls `declineInvite`. `0x074` is `blockedBy(InEvent)`, and a character with no zone cannot answer, so those ticks do not send and do not log. The clock keeps running. The decline goes out on the first tick the server will process it. A new login calls `forgetPartyHolds`, so a previous session's clock does not decline the next invite from the same player on the first tick.

The weapon wait logs `bots: <bot> waiting on a weapon` on the tick that starts it, and still accepts at two minutes. It is not a 30 second decline.

**Test.** No plan. The runner cannot hold a bot in a cutscene. Manual: invite a bot who is mid-zone. Within about 30 seconds of landing, the bot joins, or the log has the decline and a second invite is not "cannot invite". A free bot still accepts on the next tick.

## Self-review

Both reviews ran on the uncommitted diff.

Bugbot reported one finding. Its validator removed it, so there was nothing left to change.

The bot reviewer found three real problems. All three are fixed in this tree.

- `declineInvite` from `noteStaleInvite` ran while `isInEvent()` was still true (`routeRideHold` and a death cutscene). `0x074` validate is `blockedBy(InEvent)`, so the server dropped the packet, `InvitePending` stayed set, and the map would log an invalid packet every tick. The bots log already said the invite was declined. The send and the log now wait until the character is not in an event and has a zone.
- `keyAllianceTakeLead` sent `0x077` from the chat loop, which runs before the event return. That packet is also `blockedBy(InEvent)`. The lead stayed with the bot and the log said it had moved. The leader now stores the player and `deliverLeadHandoff` sends and logs on a later tick that is not a cutscene.
- `inviteHolds` lived until a think saw `InvitePending` empty. A logout skipped that think, so the next invite from the same player looked older than 30 seconds and was declined immediately. `forgetPartyHolds` runs when the bot logs in.

Two earlier defects, found while compiling, are also fixed.

- `partyHasRealPlayer` and `notePartyKeeps` were defined inside the anonymous namespace in `bot_ai.cpp` and declared in namespace `bots`. Every call was ambiguous, and `-Werror=unused-function` fired on the hidden copies. They now live in namespace `bots`, after that namespace closes. `partyLeaderName` stays in the anonymous namespace; this file can still call it.
- A successful follow used to clear the "camp" miss key, so the camp line logged again on the next tick. The key is not cleared. Each reason logs once per bot for the life of the process.

`isDead()` reads `PAI`. The follow walker checks `PAI` before it calls `isDead()` on the player.

Local compiles of `bot_ai.cpp`, `bot_keyalliance.cpp`, `bot_module.cpp`, and `bot_combat.cpp` were clean. Those objects are not the official build.

`build_worktree` returns `MCP error -32001` once the wait exceeds the tool timeout, while other jobs hold `~/src/grok-logs/.build.lock`. The tool runs `grok-job build` on the worktree. That build ran after the review fixes were in the tree:

`BUILD OK (lsb-bots-job-px2): 26 bot objects compiled — log: /home/cocien/src/grok-logs/build-lsb-bots-job-px2.log`

## Review fixes (Claude, 2026-11-29; Grok was cut off by the Cursor limit)
- A camp marked while a real player leads holds the party again (`walkTowardReal`). Only a follow order skips the camp.
- A follow order ends on its own: 30 s after the bot has caught up and the member has settled, `followId` clears ("caught up with X; follow order done"), and camping and pulling resume.
- While following a member in the same zone, the bot keeps healing, buffing and resting. Only another zone, or more than 40 yalms, holds those.
- Taking the lead needs a clear request ("make me leader", "can i lead", "give me lead", or "lead"/"leader" as the whole line). "You lead, I'll follow" no longer hands it over.
- A lead request from a member who isn't loaded here (another map, mid-zone) is left alone instead of refused.
- With a real player in the party and the bot leader on another map, members still never leave, and now walk after the leader across the boundary (MOVE_PARTY).

### Known, not fixed here
- A follow order to a member on another map process (`realFollowSubject` only sees members loaded here).
- An alliance invite to a bot leader already in an alliance (pre-existing).
- The cutscene decline path for invites.
- Log dedupe keys reused across parties.
