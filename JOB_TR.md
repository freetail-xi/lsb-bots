# Job TR: doors, lifts, boats and airships (study first, then the safe part)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Job PT just made walking robust: read `JOB_PT_NOTES.md` all the way through, especially "Seen, not built". Movement is in `bot_move.cpp` and `walkTo` in `bot_ai.cpp`. `travel()` in `bot_ai.cpp` is an instant zone change, which is how bots cross zones today.

## Why
Bots teleport between zones with `travel()`. Within a zone, they walk. A walk that meets a door that needs a click, a lift, or a boat dock gets stuck, or the bot slides through. Real players notice both. As bots walk to more places (guilds, guide fishing spots, endgame camps), this matters more.

## Step 1: study (in `JOB_TR_NOTES.md`)
- **Doors:** how a client opens a door on this server: the NPC trigger or action packet, the door's open/close animation, and how long it stays open. Find it in the server (`src/map/packets/c2s`, the `0x01A` action packet with category trigger, `scripts/zones/*/npcs/*Door*`). List the doors on the routes bots walk today: every guild in `kGuilds` (bot_trade.cpp), the shops in `bot_shops_data.h`, the AH counters, the Jeuno bazaar rows. Say which route crosses a door, and which door.
- **Lifts, elevators:** which ones exist on bot routes (Port Jeuno, Bastok Mines, Metalworks?), and how they work on the server (a transport NPC with a schedule?).
- **Boats and airships:** the server's transport system (`src/map/transport*`, the `transport` SQL). How a player boards: zones, schedule, the ticket key item or item. Could a bot ride one as a player would? What would it cost in tick time?
- **Recommendation:** for each kind, say whether bots should (a) use it like a player, (b) avoid routes that need it, or (c) keep `travel()` as it is. Weigh it: what a real player would see, risk, and the work it takes.

## Step 2: build only doors, behind `DOORS` (default false)
If the study shows a safe way: when a `walkTo` path passes within 3 yalms of a closed door NPC on a known route, the bot sends the client's trigger packet for that door (as a player clicking it), waits for it to open, then walks through. At most one door click per bot every 5 s. Log `bots: <name> opens <door> in <zone>`. If the study shows no safe way, don't build it: explain why in the notes.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while `DOORS` is off. Add it to `settings/bots.lua.example`, read with `settingOr`.
- Send the packets a client would send (`makePacket<T>()`, `send(bot, packets, *packet)`).
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types.
- When done, finish `JOB_TR_NOTES.md`: the study, the recommendation, any changes with line numbers, and a test plan for M1RV.
