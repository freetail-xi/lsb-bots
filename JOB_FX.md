# Job FX: four small bot bugs seen on the M1RV test server

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. For each bug: find the cause, fix it in the smallest way, and record the cause and the fix in `JOB_FX_NOTES.md`.

1. **The party leader's name is logged as "?".** The log says `bots: Alus joins ?'s party`. Find where that line is built and why the leader's name is empty or unknown, for example a leader in another zone or a leader who isn't loaded. Log a real name, or a party id when there's no name.
2. **Gathering bots leave a trade or event open.** When a gathering event ends, a bot can be left in a trade or event state. Find that path in `bot_trade.cpp` and the gather code, and make sure the event or trade is closed (the same packet a client would send) on every exit path, including timeouts and errors.
3. **The CH chat replies never fired on M1RV.** There were no "by level-up congrats" or "by close range" lines, even though the owner said "gz" right next to a party that had just levelled. Trace `bot_chat.cpp` and `bot_module.cpp` (`levelSeen`, `levelJob`, `leveledAt`) through every check from a real player's say to that reply. Typical suspects:
   - the level-up is recorded only in one path
   - the range check uses the wrong distance
   - the say handler returns early for unaddressed speech before the CH checks run
   - matching is case-sensitive
   - "gz" is caught by another filter first

   Fix what you find.
4. **A bot repeats a one-item NPC sell.** A bot whose bag is full mostly of kept items (crystals, seals) keeps making a shop trip to sell a single item. In `bot_shop.cpp`, only allow a trip if it would free at least 3 slots, or if the bag is full and the trip frees any slot at all. Otherwise, back off for 30 minutes.

Rules:
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types.
