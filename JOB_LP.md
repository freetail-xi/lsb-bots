# Job LP: bots always pass loot while a real player shares the treasure pool (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the same commit the test server runs). Read `JOB_ED_DESIGN.md` sections 4 and 6 (Phase 3) first. This job is that phase. Its facts are cited there.

## Why
Today, a bot that neither lots nor passes stays in the treasure pool's random-winner set. If every real player passes, or nobody answers, the server can hand the drop to a bot after 5 minutes (`treasure_pool.cpp` 524-548 under the server source). `passForPlayer` (`bot_ai.cpp`, around line 4244) only covers a real player in the bot's **own party**, and only while `INTERACTIONS` is on. An alliance mate in another party is missed. A normal non-EG party never passes at all. `lotPool` in `bot_eg.cpp` handles the EG farm case. The owner's rule is that **a bot never takes loot a real player could have**.

## What to do, behind `LOOT_PASS` (default false)
1. When `LOOT_PASS` is on, every tick, each bot whose `PChar->PTreasurePool` (or however the server exposes the bot's pool; check `treasure_pool.h` / `char_entity.h`) has **any real player** as a member (party **or alliance**, same zone, as the pool itself defines its members) sends **one** pass (`0x042`, `GP_CLI_COMMAND_TROPHY_ABSENCE`, or the struct name the server uses) for **one** pool slot it hasn't answered yet. That's at most one packet per bot per tick, so six bots clear a drop in a few seconds and then go idle.
   - "Real player" means not a bot. Use the module's existing check (the same one `passForPlayer` / `lotPool` use). Don't invent a new one.
   - "Not answered yet" means the bot isn't in that slot's lotter list. Read it the way `lotPool` / the server's pool code does.
2. **Never send a lot (`0x041`) from this path.** No lot after everyone passes either. That would be a separate owner decision and a separate key, and is not part of this job.
3. With `LOOT_PASS` off, behavior is **exactly** as today. `passForPlayer` keeps its current conditions, and `lotPool` in `bot_eg.cpp` is unchanged.
4. Where `LOOT_PASS` and `lotPool` overlap (an EG farm party with a real player in the alliance), passing must not fight `lotPool`. `lotPool` already passes everything in that case. Make sure the two don't double-send or contradict. The simplest is for the new code to skip a slot the bot has already answered.
5. Don't send while the bot is in a cutscene/event (the server refuses it). Skip while the bot can't act, the same way `passForPlayer` does.
6. Logs: one line the first time a bot passes for a given pool item, `bots: <name> passes <item> for <player>` (the first real player in the pool by name is enough). Add a census line with a count of passes, in the same style as the other census lines (`noteCensus`). Never log anything about players except their character name.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `LOOT_PASS = false` to `settings/bots.lua.example` next to `INTERACTIONS`, with a one-line comment in the same style, and read it with `settingOr`.
- Bots act only through the packets a client would send (`makePacket<T>()` + `send(bot, packets, *packet)`, like `passForPlayer`). No server internals that skip the client path, and no change to the server source.
- Real players come first. Keep tick cost low: one packet at most per bot per tick, and no scans of the whole zone. The pool is already on the character.
- Keep the code style of `bot_ai.cpp`. Put the new function beside `passForPlayer`, and call it from the same place.
- You cannot compile here; the manager compiles after you finish. Re-read every call against the server headers in `/home/cocien/src/server-ref/src`: includes, `const` correctness, member names and types. Missing includes and `const CItem*` casts broke earlier builds.
- When done, write `JOB_LP_NOTES.md`: what changed with line numbers, how "real player in the pool" and "already answered" are read (cite server `file:line`), what happens with the key off, and a test plan for M1RV (a real player + allied bot party kill a mob; every bot passes; the player's lot wins; an unwanted drop is not handed to a bot at 5 minutes).
