# Job IQ: inventory size the way players earn it (PLAYER_BAGS) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail, with LSB's YAML enums: `xi::Container` and so on).

## The owner's decision
Bots get things the way players do. Today `prepare` grows every bot's inventory straight to 80 (`bot_gear.cpp` ~1185, `changeContainerSize`; see `JOB_GR_NOTES.md` "Non-item grants"). The owner approved converting this to the player way as a later job: that's this job.

## What to do, behind `PLAYER_BAGS` (default false)
- With it on, `prepare` doesn't grow the inventory. The bot keeps what it has and earns more the way a player does on this server: the Moogle inventory quests (e.g. "The Gobbiebag" series and whatever this server uses: find them in `scripts/quests/` / the Moogle/Bastok/Jeuno NPCs, with their item turn-ins and gil costs), done with the existing mission/quest step runner in `bot_mission.cpp` (talk, trade, event option) and items obtained the player way (GR's `PLAYER_ITEMS` paths: vendor, craft, gather, mob drop).
- Only key bots (`endgameBot`) run the quests in this job. Pool bots keep their current size (no grant, no shrink).
- A bot that can't get a turn-in item logs `bots: <name> bag quest waits: <item> (<reason>)` once per hour and carries on.
- With `PLAYER_BAGS` off, everything is exactly as before (the grant to 80 stays).

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `PLAYER_BAGS = false` to `settings/bots.lua.example` (one-line comment).
- Bots act only through client packets. Reading quest state is fine; writing it is not. Real players come first at NPCs.
- Movement: use whatever the step runner uses (instant `travel`, or the MOVE_* route when on).
- Keep tick cost low. Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_IQ_NOTES.md` (each quest's NPC, items, costs and events with `file:line`; key-off behaviour; what you couldn't confirm) and **`JOB_IQ_TEST.json`** (vana-tester format, see `JOB_KA.md`).
