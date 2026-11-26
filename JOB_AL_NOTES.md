# Job AL notes

`bots.ALLIANCE` defaults to false. Nothing below runs while it is off, except one pointer check: a party that is already in an alliance leaves that alliance before a breakup, because the server refuses `0x070` Kind Party while `m_PAlliance` is set. A party that is not in an alliance sends the same packets as before.

This tree was not compiled. The manager compiles it.

## What changed

`settings/bots.lua.example:124` adds `ALLIANCE = false` next to `LOOT_AFTER_PASS`. `bots.h:68` reads it with `settingOr<bool>("bots.ALLIANCE", false)` in `allianceOn()`. `bots.h:434` adds `Bot::allianceTrustsAt`, the tick a pending alliance invite first asked its trusts to leave. `bots.h:631` declares `leaveAlliance`. `settings/bots.lua` was not edited.

`bot_ai.cpp`

- `196-201` `sendAllianceLeave` sends `0x06F` Kind Alliance.
- `203-217` `leaveOrBreakUp`, when the bot is the party leader and the party is in an alliance, sends that leave before the existing `0x070` Kind Party. A member who is only leaving still sends `0x06F` Kind Party, as before.
- `4216-4255` `lookAlliance` is the one alliance walk per think. It returns immediately when the key is off, or when this bot has no alliance, so those thinks do not walk `partyList`. While it does walk, it counts pool characters as bots and the first real player (`TYPE_PC` and not `isPoolChar`, the same test `passForPlayer` uses) as the player. `getMainParty()` is not a member walk; its leader is kept for follow.
- `4257-4294` `releaseOwnTrusts` sends `0x01A` ActionID Talk at each of this bot's own trusts (`PMaster == this bot`, and not already `released()`). Fishing calls `releaseRod` first, crafting calls `stopCrafting`, a bazaar calls `bazaarShut` when `INTERACTIONS` is on. Those three refuse Talk, so the trust packet waits for the next tick.
- `4296-4356` `allianceTrustsClear`. `HasTrusts()` is the server's own check. Empty means accept. A trust owned by a real player in this party cannot be released by a bot packet, so the invite is declined and logged: `bots: <name> declines alliance with <player>: a party member's trust cannot be released`. The bot's own trusts are removed about two seconds after Talk (`QueueAction` in `0x01a_action.cpp`), so the invite waits up to six seconds and then declines with `trusts did not release` if they are still out.
- `4358-4374` `kickFromParty` sends `0x071` Kind Party. `UniqueNo` and `ActIndex` are 0. The name is copied into `sName`.
- `4376-4404` `spareBot` is the lowest-level non-leader pool character in the party. A tie takes the later `members` index, which is the later join (`AddMember` uses `emplace_back`).
- `5429-5437` `leaveAlliance` sends `0x06F` Kind Alliance only when this bot leads its party and the party is in an alliance. The party stays.
- `5803` `think` calls `lookAlliance` once. Own-party `hasRealPlayer` or `company.player` sets `withPlayer` and clears the 20 second grace (`5840-5843`). Seeing a real player stores that player's name on the alliance id (`5824-5830`).
- `5848-5896` grace expiry. In an alliance the party does not call `leaveOrBreakUp`. The first bot to notice logs `bots: alliance <id> continues without <player>, <n> bots`. `<n>` is the count from the one walk, so parties on another map process are not in it. If `GetLeader()` is null or not a pool character, the lowest-id bot in that party logs once: `bots: <name>'s party has no bot leader after <player> left`.
- `5901-5912` after the player is gone, a bot who leads a short allied party calls `beginRecruit` when it has no recruit row, and sets `atCamp` while `campAvg` is still 0. That blocks the short-party disband in `formParties` without starting a head-out (head-out wants a full party or `depart`). The existing fill loop then puts one name on `bot.invites` per grouping interval, and `think` sends the party invite it already sent.
- `6029-6037` any bot in a party whose leader holds an alliance invite releases its own trusts, so members do not wait for the leader's think.
- `6046-6124` the accept arm. An alliance invite is accepted only when the key is on, this bot leads a party, and that party is not already in an alliance. The same `INTERACTIONS` close (fishing, crafting, bazaar) runs first. `allianceTrustsClear` must succeed before `acceptInvite` (`0x074` Res Accept). With the key off, the invite was rewritten and the bot already left its party, so only the old `PParty == nullptr` arm runs.
- `6152-6165` a join request (`GP_SERV_COMMAND_PARTYREQ`, the path JOB_IX handles). If the key is on, the party is full and in an alliance, the asker is a real player, and the asker is not already in a party, the leader kicks `spareBot` and then calls the existing `invite`. The kick is processed before the invite returns, so the slot is free. Log: `bots: <name> makes room for <player>`.
- `6233-6237` when the alliance has a real player and this bot leads its party, and nothing else set a follow target (`followId` still wins), the guide is the main-party leader. Other bots keep `leaderOf`.
- `6274` an in-progress head-out is dropped while a real player is in the alliance.
- `6291-6311` camp depart, `watchCampLevel`, `startHeadOut`, and `joinOuting` do not run while a real player is in the alliance. With the key off, `company.player` is false, so this condition is the old `!bot.citizen` check.
- `6316` a recruit in the wrong zone does not `travel` to the camp zone while a real player is in the alliance.
- `6502` `pull` does not run then.
- `6525` and `6626` `autoCamp` and the hunt branch do not run then. `autoCamp` returns false when `withPlayer` is set, but a party can still be the puller with a `campSpot`; both are skipped here so the leader follows instead.
- `6680-6690` that party leader calls `follow` and does not hold `campSpot`. `bot.stay` still holds. Members keep the old camp-or-follow path.

`bot_module.cpp`

- Includes `map/alliance.h` and `map/party.h`.
- `605-606` and `632-679` `OnIncomingPacket`. This runs before the server handles `0x06E`. A pool bot's own invite still returns at `609`. Citizens still return. When the key is on, the target leads a party, and the sender is a real player or their party contains one, the kind is not rewritten and the bot does not `leaveParty`. If the target is not yet allied and the sender's alliance `isFull()` (3 parties, `alliance.cpp` `139-144`), the first allied party that has no real member and whose leader is an online bot calls `leaveAlliance`. `removeParty` updates `partyList` and the database before it returns, so the invite that follows sees a free slot. Log: `bots: <name> makes room for <player>`, using the leaving leader's name. Anything else, including the key off, still rewrites Kind Alliance to Kind Party and falls through to `leaveParty`.

## Owner rules

Up to 18 bots. The server allows 3 parties. This job does not add another cap and does not refuse a third party. A real player's alliance invite to a bot leader is left as an alliance invite, so a player can hold three bot parties.

A real player who wants a spot gets one. Two cases:

- Their party cannot be the fourth party. On the invite packet, before the server rejects it, one all-bot party leaves the alliance. A party that contains a real player is never the one removed. The leaving leader has to be on this map process; `partyList` on another process is not walked, and there is no zone scan. If every other party has a real player, or the only all-bot leader is unloaded, nobody leaves and the server rejects the invite.
- They ask to join a full bot party that is already in an alliance. The leader removes one non-leader bot, lowest level, last to join on a tie, then sends the party invite. A real player in that party is not removed. An asker who already has a party is not kicked for, because that invite cannot land in this party.

When the real player leaves, logs out, or is off the local member list for more than `kPlayerGoneGrace` (20 seconds, the existing zoning grace), the bot parties stay in the alliance and do not break up. A party with a free slot refills through `beginRecruit` and the existing invite loop. While no real player remains, nothing else changes: follow, camp, and pull go back to what they do for a bot party.

A bot ends up leading after a real leader logs out or leaves, because `RemovePartyLeader` (`party.cpp` `493-511`) selects another member and `SetLeader` runs before the next think. That new leader's party id changes to their character id, so an old recruit row no longer matches and `beginRecruit` starts a fresh one. `formParties` may drop the orphan on its next 4 second pass. Invites then go out at the existing rate, one per grouping interval.

The case this cannot fix from a client packet: the leader only zoned off this process. `PopMember` (`party.cpp` `441`) sets `m_PLeader` to null, and the database still names the player who left the zone. `0x077` Group Change 2 requires `isPartyLeader()` (`GetLeader() == sender`), so a bot cannot take the lead while the pointer is null, and this job does not call `SetLeader` itself. That party logs `no bot leader` and does not refill until a bot is actually the leader. Logout and an explicit leave do not hit this case.

Trusts. There is a client path: Talk (`0x01A` ActionID `0x00`) is what a player uses, and only the master is accepted (`0x01a_action.cpp` `208-245`). Each bot releases its own. The accept waits until `HasTrusts()` is false, because removal is queued. A trust mastered by a real player in the bot party cannot be released by any bot packet; the invite is declined and the reason is logged. Entry items and raid leadership are not built here.

Real players come first. The key off, a party with a real member, and a join request from a bot do not kick anyone and do not drop a party from an alliance. The make-room walks skip any party that has a real member.

Tick cost. One `partyList` walk per bot per think, and only while the key is on and this bot is in an alliance. `getMainParty()` does not walk members. `isFull()` hits the database on the invite packet, not on think. The refill uses `members.size()` rather than `IsFull()` so a think does not query the party count.

## Key off

`lookAlliance` returns before it touches `partyList`. `withPlayer`, the 20 second breakup, follow, camp, pull, and hunt are unchanged. An alliance invite is rewritten to a party invite and the bot leaves its party first, which is the old `OnIncomingPacket` behaviour. No kick, no trust Talk, no alliance accept. `leaveOrBreakUp` sends an alliance leave only when `m_PAlliance` is already set. With the key off that pointer is null, so the packet is the same `0x070` Kind Party as today.

Turning the key off while a party is already allied is the one mix: the next breakup does send the alliance leave, because otherwise `0x070` is refused and the party cannot break. A party that never joined an alliance is unchanged.

## M1RV

1. Key off. Alliance-invite a bot who leads a bot party. The log says the invite is taken as a party invite. The bot leaves its party and joins the player's party if there is room. It does not form an alliance.
2. Key on. Six bots in their own party, a bot leading. Alliance-invite that leader. The bot party stays intact, joins the alliance, and its leader follows the main-party leader. The other five follow their own leader. They do not camp and do not pull. If any bot had a trust out, it is Talked away before the `0x074` accept. A trust mastered by a real player in that party declines the invite instead, with the log above.
3. Fill that bot party to six. From a real player who is not in a party, request to join it. One non-leader bot is removed. The log is `bots: <leader> makes room for <player>`. The player is invited into the free slot.
4. With three parties already allied, alliance-invite another bot leader. One all-bot party leaves the alliance first, same log, and the new party can join. A party that still has a real player is not the one removed.
5. Log the player out. After 20 seconds the parties are still allied. The log is `bots: alliance <id> continues without <player>, <n> bots`. A bot leads the party the player was in. A party with a free slot sends party invites to free bots and fills. The alliance is not disbanded.
6. A bot who does not lead a party, key on, still gets an alliance invite rewritten to a party invite and joins the player's party if there is room.
