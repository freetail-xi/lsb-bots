# Job AL: bots join, stay in, and leave a real player's alliance (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the commit the test server runs). Read `JOB_ED_DESIGN.md` first: section 2 (joining an alliance, with what the bots do today and `file:line`), section 6 Phase 1, and **section 8 (the owner's answers)**. Also read `JOB_IX.md` / `JOB_IX_NOTES.md` (how bots already handle a real player's invite and join request), `JOB_LP.md` and `JOB_LL.md` (loot, already done here).

## Why
Bots should fill out a real player's alliance for endgame content. Today an alliance invite to a bot is rewritten into a party invite (`bot_module.cpp` around 629-634), `withPlayer` only sees the bot's own party (so a bot party in an alliance breaks up 20 seconds after it joins), and `leaveOrBreakUp` only ever leaves the party.

## The owner's rules (JOB_ED_DESIGN.md section 8)
- Up to **18 bots** in one alliance (3 full parties), **but a real player always gets priority**: if a real player wants a spot, a bot makes room.
- **When a real player leaves, the bots keep the raid going** and replace that player with another bot if they can. They don't disband.
- **Bots dismiss their own Trusts** before taking part in an alliance (the server refuses alliances with Trusts, `0x074_group_solicit_res.cpp` 83-86).
- (Entry items and raid leadership are a later job. Don't build them here.)

## What to do, behind `ALLIANCE` (default false)
1. **Accept an alliance invite.** When the key is on and a real player (or a party that contains a real player) sends an alliance invite (`0x06E` `Kind` Alliance) to a bot that leads its own bot party, don't rewrite it to a party invite. First dismiss any Trusts in the bot's party (find the client packet or command a player uses to release Trusts; if there is no client-path way, decline the invite and log why), then accept with the same `0x074` the party path already sends (`acceptInvite`). Keep the existing `INTERACTIONS` behaviour of closing fishing, crafting or a bazaar first.
2. **Alliance awareness.** Add a helper "this bot's alliance contains a real player" (any member of any party in `PParty->m_PAlliance`), using the module's existing real-player check (`isPoolChar` / the one `passForPlayer` uses). While it's true:
   - `withPlayer` (or the 20-second breakup) treats the alliance as "with a player". The bot party must not break up just because its own party has no real member.
   - That bot party doesn't `autoCamp` and doesn't pull on its own. Its leader follows the **alliance's main-party leader** with the existing `follow`. The other bots follow their own leader as today. No new movement code.
3. **Player priority.** If a real player asks to join a **full** bot party that's in an alliance (the same join-request path `JOB_IX` handles), or a bot party blocks the alliance from taking a real player's party because the alliance already has 3 parties, a bot makes room. In the first case, the bot party's leader removes one non-leader bot (the lowest level, or the last to join) and then invites the player. In the second case, the bot party leaves the alliance (`0x06F` `Kind` Alliance from its leader). Log `bots: <name> makes room for <player>`.
4. **The player leaves.** When the alliance had a real player and now has none (the player logged out, left or zoned away for longer than the existing grace, `kPlayerGoneGrace`), the bot parties **stay together**. If a bot party lost its leader, the server or the existing code picks a new one; make sure a bot ends up leading. Any party with a free slot refills it with a free bot using the existing invite/fill code (the "party still filling keeps sending invites" path). While no real player is in the alliance, it keeps the alliance and nothing else changes (later jobs decide what an all-bot raid does). Log `bots: alliance <id> continues without <player>, <n> bots`.
5. **Leave cleanly.** Add a leave that sends `0x06F` `Kind` Alliance from the bot party's leader (only the leader may send it, `0x06f_group_leave.cpp` 46-62), used by step 3 and by any existing path that would make a bot party in an alliance break up. Then `Kind` Party if the party itself should break, as today.
6. With `ALLIANCE` off, everything is **exactly** as today, including the invite rewrite.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `ALLIANCE = false` to `settings/bots.lua.example` near `INTERACTIONS` / `LOOT_PASS`, with a one-line comment, and read it with `settingOr`.
- Client packets only (`makePacket<T>()` + `send(bot, packets, *packet)`). No server internals that skip the client path, and no server changes.
- Real players come first everywhere.
- Keep tick cost low: at most one alliance-pointer walk per bot per think, and no zone scans.
- Keep the code style. Reuse `acceptInvite`, `leaveOrBreakUp`, `follow`, `leaderOf` and the fill/invite code; extend them rather than duplicating them.
- You cannot compile here; the manager compiles after you. Re-check every call against `/home/cocien/src/server-ref/src` headers: `CAlliance` / `CParty` member names, `m_PAlliance`, `getMainParty`, packet struct fields, includes, `const`.
- When done, write `JOB_AL_NOTES.md`: what changed with line numbers, how each owner rule is met (or why one couldn't be, e.g. no client-path Trust release), key-off behaviour, and an M1RV test plan (the player alliance-invites a bot leader; the bot party joins and follows; a full-party join request makes room; the player logs out and the bots stay and refill; the key off means a party invite as before).
