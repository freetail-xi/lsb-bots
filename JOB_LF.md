# Job LF: is a logged-out bot's character still referenced after it is freed? (2026-11-28)

This worktree is sync9 (`5e4fae4`), now on the test server. The sync8 soak crashed once with heap corruption (SIGSEGV in `_int_malloc` from an unrelated `std::vector` push_back in `combatSpot`; backtraces in this folder). Job HC audited the sync7→sync8 diff and found no bad write in the new code (`JOB_HC_NOTES.md`, copied here). Its strongest lead: **the bot logout free.** A bot logged out (`... logged out (574 online)`) 40 ms before the crash, `logout()` frees the character (`PChar.reset()`), and something in server code (a mob's enmity or battle target, a party or alliance slot, a trust, a linkshell, the zone's char list or spawn lists, a pet's master, a pending packet, a timer, a Lua reference, `gEventBot`) may still hold the freed `CCharEntity*` and write to it between ticks.

## What to do
1. Read the bot module's logout path end to end (`bot_module.cpp` `logout`, and everything it calls) and compare it with how the server logs a real player out (`map/utils/charutils`, `map/zone*.cpp`, `map/packet_system`, `CCharEntity` destructor, `zoneutils`, `PartyUtils`/`CParty::RemoveMember`, `CLinkshell`, enmity containers `CEnmityContainer`, `CMobEntity` targets, `CBattleEntity::PPet`, trusts, the zone's `DecreaseZoneCounter`/`m_charList`, spawn lists `SpawnPCList`, `charutils::SaveCharPosition`, timers, `luautils` references). Read only in `/home/cocien/src/server-grokbuild/src`.
2. List every reference the server's own logout clears and check whether the bot logout clears it too, **in the right order** (before the free). Pay special attention to: mobs that have the bot in their enmity list or as battle target (a mob mid-fight with a bot that logs out), the bot's pet or trusts, a party/alliance it was in or leading, a linkshell pearl, pending zone change, and the bot as the `PLeader`/`PTarget` of other bots (`gOnline` entries holding pointers).
3. Fix every gap: clear the reference before the free, the same way the server does, or delay the free to a safe point in the tick. Change only memory safety, not behaviour.
4. Write `JOB_LF_NOTES.md`: each reference (server file:line where the server clears it, bot file:line where it does or doesn't), what you changed, and how likely each one is to be this crash.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors.
