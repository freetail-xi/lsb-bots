# Job IX notes

`INTERACTIONS` defaults to false (`settingOr`, `bots.h`). With it off, every path below is the old one. With it on, the cells marked fixed send the client's packet and log `bots: <name> <case> with <player>`.

## Matrix

Columns: (1) party invite to the bot (2) player asks to join the bot's party or alliance (3) player opens a /trade (4) player browses or buys the bazaar (5) tell or /say (6) /check (7) player attacks the bot's mob, or claims it first (8) player stands on the fishing spot, gather point, or bazaar spot (9) player follows, or /wave /bow /cheer /dance (10) player is in a zone the bot is about to leave, or zones in where the bot is.

Shared behavior, every row, unless the cell says otherwise:

- (1) A real player's party invite is rewritten from alliance to party, and the bot leaves its own party first so the invite can land (`bot_module.cpp` OnIncomingPacket). Citizens decline (`bot_citizen.cpp` `declineInvite`). Everyone else accepts with `GP_CLI_COMMAND_GROUP_SOLICIT_RES` after a cast finishes (`bot_ai.cpp` `acceptInvite`). Right for a bot that is not fishing, crafting, or in a bazaar.
- (2) A `/prcmd` join request becomes a party invite when the asker is in the level band and the bot leads or is alone (`bot_ai.cpp`, the `joinRequest` block). Bots do not open alliances. A full party is refused by the server's invite handler. Right.
- (3) Was wrong on every row. The server sets `TradePending` on both sides and pushes `GP_SERV_COMMAND_ITEM_TRADE_REQ` (`0x032_trade_req.cpp`). The bot used to drop that packet. The player's window sat until the 60s "recent invite" lock. Fixed: `declineTrade` sends `GP_CLI_COMMAND_TRADE_RES` Kind Cancell. The bot never sends Make, so a one-sided gift cannot move. Logout sends the same cancel before `removeCharFromZone` (`bot_module.cpp` `logout`).
- (4) A bazaar buy is the server's bazaar packets. The bot records the sale in `watchSales` (`bot_shop.cpp`). No bazaar open means the server tells the player there is nothing to browse. Right. A priced bazaar that zones uses `bazaarClearForTravel` first, which also tells customers the bazaar closed.
- (5) Chat is read in `think` from `GP_SERV_COMMAND_CHAT_STD` and answered in `bot_chat.cpp`. Fish and craft stop the trip on a real player's say or tell (`playerTalking` in `bot_trade.cpp`). A shop trip does the same (`bot_shop.cpp`). Other activities keep working and may reply. Right.
- (6) `/check` is the client's read of the character update. Bots are real characters. A bazaar sets the inspect message with `GP_CLI_COMMAND_INSPECT_MESSAGE` (`sendComment` in `bot_shop.cpp`). No bot handler is required. Right.
- (7) Choosing a new mob already uses `leaveForPlayers` (`bot_world.cpp`) and `skipMob` / `huntTarget`. Attacking a mob the bot already claimed does not take the claim, and the bot keeps fighting. That part is right. The focus, once set, used to stick until the mob died, so a player who claimed first left the bot walking into the pull and retrying engage. Fixed for solo and farm (and any other focus) in `combatTarget`: if someone outside the party owns it, or it is unclaimed and `leaveForPlayers` is true, the focus is dropped and `nextHunt` is cleared so another mob is picked this think. The party's own claim is kept.
- (8) Only fish, gather, and a bazaar sit have that spot. Other rows have nothing to yield. Fixed for those three: a real player within 2 yalms, the bot moves inside the same water, to the far side of the HELM point (still inside the 4-yalm stand), or to another row spot.
- (9) Following needs no answer. Emotes were already answered (`emoteReply`, client's `GP_CLI_COMMAND_MOTION`), including a targeted emote at any distance under 30 yalms on the send, with no per-player clock, and a dance could come back as a clap. Fixed for a targeted /wave, /bow, /cheer, or /dance within 10 yalms: the same emote, 1–3s later, at most once per player per 5 minutes. Other emotes stay on the old path when the flag is off, and when the flag is on if they are not one of those four.
- (10) A player zoning in marks the zone occupied (`occupiedZones`), so a bot that was idle starts its activity again. Citizens stagger their next walk (`citizenPause` / `citizenAct`). A bazaar that is about to zone clears prices first. Right. Logout with the flag on also shuts a bazaar, so a customer is not left in the buy window (`bazaarShut` from `logout`).

Per row, only where it differs:

| Activity | What differs |
| --- | --- |
| Solo hunt | (7) fixed in `combatTarget`. (8) no fishing/gather/bazaar spot. |
| Seeking | Same as solo for (7) if it has a focus. It wanders (`runSeeking`) and does not hold a fish, gather, or bazaar spot. |
| Farm | Same as solo for (7). |
| Gather | (8) fixed in `onGatherTrip`. An invite already ended the trip via `stopGather` once the bot was in the party. |
| Fish | (1) fixed: the rod packet (`releaseRod` / `RequestEndMiniGame` then `RequestRelease`) goes out, and the accept waits until `isFishing()` is clear. (5) a say or tell already ended the trip. (8) fixed in `onFishingTrip`. |
| Craft | (1) fixed: `CanChangeState` is false for the whole synth, so the accept waits until that state ends and the animation is already cleared. `stopCrafting` then runs `finishSynth` before the accept. (5) a say or tell already ended the trip. (8) the guild stand is not one of the three spots. |
| NPC shop | (5) a say or tell already aborts the trip. (8) no such spot. The shop uses NPC packets, not a player /trade. |
| Bazaar sit | (1) fixed: `bazaarShut` (menu, zero each price, publish) before the accept. The old `bazaarCloseMenu` only published, which left the bazaar up. (4) right, sales logged. (8) fixed once seated; the walk there already skipped a spot `nearSeller` said was taken, and that includes a player. |
| Auction trip | No personal spot, no player trade. The house is the server's auction packets. (8) n/a. |
| EG farm | (2) a real player in the party or alliance makes `realCompany` true: the party passes loot, pulls nothing new, and follows (`bot_eg.cpp`). (7) pulls already call `leaveForPlayers`. (3) and a non-EG party pool were the stuck part: a regular party never lotted or passed, so the pool waited out `treasure_livetime` (5 min) and could hand the drop to a bot. Fixed: `passForPlayer` sends `GP_CLI_COMMAND_TROPHY_ABSENCE` when a real player is in the party, before `egAct`. |
| EG bazaar | Same sit as the Jeuno row (`onBazaarSit`), so (1), (4), and (8) match the bazaar row. |
| Citizen | (1) decline, unchanged. (2) invites are cleared. No hunt, so (7) and (8) do not apply. (10) pause when the zone empties, resume staggered when a player is back. |
| Resting | (1) the accept is not a weapon action, so /heal does not block it. The bot stands when it next has to swing. (9) the emote is sent before `rest()` returns. |
| Logging out | (3) and (4) fixed in `logout` when the flag is on: cancel the trade, shut the bazaar, then `removeCharFromZone`. `think` is skipped once logout is queued, so this is the path that still runs. |

## Changes

All of this is behind `interactionsOn()` except the declarations and the example setting.

- `bots.h`: `interactionsOn()` (line 62), `emotePolite` (397), `declineTrade` and `noteInteraction` (583), `releaseRod` (593), `bazaarShut` (620), `realPlayerAt` (761).
- `settings/bots.lua.example` line 113: `INTERACTIONS = false`.
- `bot_ai.cpp` `declineTrade` (4116): client's trade cancel. Log `declines trade`.
- `bot_ai.cpp` `passForPlayer` (4140), called at 5270 just before `egAct`: pass one pool slot a tick. Log `passes loot`.
- `bot_ai.cpp` `combatTarget` (319): drop a focus a player claimed first, or that `leaveForPlayers` would have refused. Log `yields claim` at 362.
- `bot_ai.cpp` invite block (the `InvitePending` arm in `think`): reel in and accept on the next tick, wait while the synth state refuses `CanChangeState` (that state is the whole synth; it clears the animation before it ends), `bazaarShut`, then the old stop and `acceptInvite`. Logs `ends fishing`, `ends crafting`, `closes bazaar`.
- `bot_ai.cpp` emote receive (4741) and send (log at 5518): same emote, 1–3s, 10 yalms, 5 minutes. Log `returns emote`.
- `bot_ai.cpp` `onGatherTrip` (log at 2310): step to the far side of the point. Log `yields spot`.
- `bot_ai.cpp` `flushInteractions` (4094): every 10 minutes, `bots: interactions: trade N, invite N, emote N, claim N, spot N, pass N`. The first interval only arms the timer.
- `bot_trade.cpp` `releaseRod` (1333), `shiftCast` (1400), and the check in `onFishingTrip` (log at 1530): release the line, then another cast in the same area. Log `yields spot`.
- `bot_shop.cpp` sit check (log at 2041) and `bazaarShut` (2087): another row spot, and the close packets. Log `yields spot` on the move.
- `bot_world.cpp` `realPlayerAt` (280): the real player within a distance, for those logs.
- `bot_module.cpp` `logout` (2418): `declineTrade` and `bazaarShut` before the character is removed.

## Settings

`bots.INTERACTIONS`, bool, default false, read with `settingOr`. `settings/bots.lua` was not edited. Copy the key from `settings/bots.lua.example` to turn it on. `PLAYER_LEEWAY` is still what "near a player's mob" means.

## Assumptions

- A player /trade is never a trade the bot means to complete. Gather and NPC shops use their own packets, not `TradePending`.
- Cancelling is the client's `0x033` Kind Cancell. That packet is refused in a cutscene, so a trade opened during a gather event is cancelled on the first tick after the event. That can be past 10s if the cutscene is long.
- "Same emote" is /wave, /bow, /cheer, /dance only. Other emotes keep today's reply when they are not one of those four.
- A mob the bot's own party already claimed is not yielded. A mob the bot itself claimed is not yielded just because a player hits it.
- The treasure pass is one slot a tick, and only when a real player is in that party. Alliance mates have their own pool. EG still passes on its own when `realCompany` is set; this pass runs first so the drop is not lotted in the same tick.
- A fishing shift stays inside the same `fishing_area` when that area has a shape. A whole-zone fish row uses `spotNear`. If nothing is 4 yalms from the player, the bot stays.
- Logs use the character name only. If the other character is not on this map process, the action still happens and the line is skipped.
- Nothing here was compiled.

## Test plan (M1RV)

Turn `INTERACTIONS` on. With it off, a /trade should still sit, and a wave should behave as before.

1. /trade a gil stack or an item to a bot that is standing, fishing, and sitting a bazaar. The trade window should close on its own within a few seconds. The item and gil are still yours. The bot never accepts. Log: `declines trade`.
2. Invite a bot that is mid-cast on a fish, mid-synth, and seated with a bazaar open. The rod should come up, the synth should finish, the bazaar should close (your buy window too, if you had it open), and only then should the bot join. Logs: `ends fishing`, `ends crafting`, `closes bazaar`.
3. /wave, /bow, /cheer, and /dance a bot from inside 10 yalms, targeted. The same emote comes back after a second or three. A second wave inside 5 minutes does not. From past 10 yalms, those four do not get that reply.
4. Tag a mob a solo or farm bot is walking to, before it engages. The bot should drop it and pick another. Log: `yields claim`. Hit a mob the bot has already claimed: it keeps fighting.
5. Stand on a fishing spot, a gather point, and a seated bazaar spot. The bot should reel in if the line is out, then move. The gatherer stays in range of the point. The bazaar moves to another spot on the row. Log: `yields spot`.
6. Join a bot party, kill something, and leave the lot sitting. The bots should pass. The drop should be yours once you lot, not a bot's after the timer. Log: `passes loot`.
7. Open a bot's bazaar and buy one stack. You pay the listed price and get the item. Log from `watchSales`, not from this flag.
8. After about 10 minutes with the flag on, one line: `bots: interactions: trade N, invite N, emote N, claim N, spot N, pass N`.
