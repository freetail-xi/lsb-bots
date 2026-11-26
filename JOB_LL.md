# Job LL: a bot may lot once every real player in the pool has passed (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the commit the test server runs). Read `JOB_LP.md`, `JOB_LP_NOTES.md`, `passLoot` in `bot_ai.cpp` (Job LP, already committed here), and `JOB_ED_DESIGN.md` section 4 and section 8 answer 3.

## Why
The owner decided: **a bot may lot when no real player wants the item.** Job LP made bots always pass while a real player shares the pool. Today, a drop that every real player passes waits out the 5-minute timer. Then it goes to a random member who hasn't passed, or is lost if everyone has passed. A bot that wants it should be able to take it.

## What to do, behind `LOOT_AFTER_PASS` (default false; only does anything when `LOOT_PASS` is also on)
1. In `passLoot`, for a slot this bot hasn't answered: if **every real player** in the pool (same "real player" test as `passLoot`) has **passed** that slot (`hasPassedItem` for each one), the bot may **lot** (`0x041`, `GP_CLI_COMMAND_TROPHY_ENTRY` or the server's struct name) instead of passing, but only if **both** of these hold:
   - the bot has a free inventory slot, and the item isn't Rare (`ITEM_FLAG_RARE` or however the server marks it) while the bot already holds one; and
   - the item is useful to it: the existing module helpers count it as wanted (e.g. `wantedItem`, a craft ingredient, a supply plan, something it can sell; reuse what's there, don't build a new valuation). If you can't tell, **pass**.
   Otherwise, pass as LP does.
2. If any real player hasn't answered the slot yet, **wait**: send nothing for that slot this tick and move on to the next unanswered slot. A real player who lots always wins anyway (the highest lot wins), but don't race them. Only lot after all of them have passed.
3. Bots don't compete hard with each other: at most **one bot per slot** lots. The simplest rule is that the bot with the lowest char id among the pool's bots that want the item lots, and the others pass. The server picks the highest lot among bots that lotted anyway, so this just avoids several bots lotting the same junk.
4. Still one packet per bot per tick at most, and nothing while in an event.
5. With `LOOT_AFTER_PASS` off, `passLoot` is exactly as LP left it. With `LOOT_PASS` off, nothing in this job runs.
6. Logs: `bots: <name> lots <item> after <player> passed` (the first real player's name only), plus a `lots` count added to the LP census line.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `LOOT_AFTER_PASS = false` to `settings/bots.lua.example`, right after `LOOT_PASS`, with a one-line comment, and read it with `settingOr`.
- Client packets only (`makePacket<T>()` + `send(bot, packets, *packet)`). No server internals that skip the client path, and no server changes.
- Real players come first: never lot while any real player hasn't answered, and never lot a slot a real player has lotted (they win anyway, but don't add noise).
- Keep tick cost low, and keep the code style. Stay inside `passLoot` and small helpers beside it.
- You cannot compile here; the manager compiles after you. Re-check every call against `/home/cocien/src/server-ref/src` headers: includes, `const`, member names and types (e.g. how `TreasurePoolItem` stores lotters, how item flags are read).
- When done, write `JOB_LL_NOTES.md`: what changed with line numbers, how "every real player passed", "useful to the bot" and "one bot per slot" are decided (cite `file:line`), key-off behaviour, and an M1RV test plan.
