# Job IX: what happens when a real player deals with a bot mid-activity

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Bots now solo, farm, gather, fish, craft, shop at NPCs, sit bazaars (`bot_shop.cpp`), use the auction house (`bot_auction.cpp`), farm endgame camps (`bot_eg.cpp`), live as townsfolk (`bot_citizen.cpp`), and chat through an LLM (`bot_chat.cpp`, `bot_orders.cpp`, `bot_brain.cpp`).

## Why
More activities mean more ways a real player runs into a bot. Each one should look like a person reacting, never a stuck or broken character, and never cost the player anything.

## Step 1: the matrix (write it first, in `JOB_IX_NOTES.md`)
Rows: every bot activity state (solo hunt, seeking, farm, gather, fish, craft, NPC shop trip, bazaar sitting, auction trip, EG farm party, EG bazaar, citizen, resting, logging out).
Columns: a real player
- sends a party invite (and a bot is the one invited)
- asks to join the bot's party / alliance
- opens a /trade
- browses the bot's bazaar, buys from it
- sends a tell, /say near it
- /checks it
- attacks the bot's mob, or claims it first
- stands on the bot's fishing spot, gather point, or bazaar spot
- follows it, or targets it with an emote (/wave, /bow, /dance)
- is in a zone the bot is about to leave, or zones in where the bot is
For each cell: what the code does today (with file:line), and whether that is right.

## Step 2: fix the wrong cells, behind `INTERACTIONS` (default false)
Priorities, in order:
1. Anything that can lose a player items or gil, or leave a trade window or treasure pool stuck. Bots never accept a /trade that gives them anything for nothing, and close any trade window they don't use within 10 s (the client's cancel packet).
2. Anything that leaves the bot frozen: an invite while fishing, crafting, or in a bazaar should end that activity cleanly first (rod packet / synth finish / bazaar close) before joining.
3. Emotes: a targeted /wave, /bow, /cheer or /dance from a real player within 10 yalms gets the same emote back after 1-3 s, at most once per player per 5 minutes (the client's emote packet, not a direct broadcast).
4. A real player claiming the bot's mob first: the bot lets it go, as `PLAYER_LEEWAY` intends, and picks another.
5. A real player standing on the bot's spot: the bot moves to another spot within the area.
Logs: one line per handled case, `bots: <name> <case> with <player>`. A census line with counts.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while `INTERACTIONS` is off. Add it to `settings/bots.lua.example`, read with `settingOr`. Never refer to players by anything other than their character name in logs.
- Send the packets a client would send (`makePacket<T>()`, `send(bot, packets, *packet)`); don't call server internals that skip the client path.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke an earlier build.
- When done, finish `JOB_IX_NOTES.md`: the matrix, the changes with line numbers, the settings, assumptions, and a test plan for M1RV (what the owner should try in game).
