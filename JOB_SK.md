# Job SK: bots follow a real player's alliance into Sky (Tu'Lia) (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the commit the test server runs). Read `JOB_ED_DESIGN.md` first: section 1 "Sky", section 3 (what a bot does inside, plus the shared rules and the Sky row), section 6 Phase 2, and section 8 (the owner's answers). Then `JOB_AL.md` / `JOB_AL_NOTES.md` (Job AL, already here: alliance join, `lookAlliance`, the leader follows the main-party leader) and `JOB_LP.md` / `JOB_LL.md` (loot).

## Why
With `ALLIANCE` on, a bot party can join a real player's alliance and its leader follows the main-party leader. Sky (Hall of the Gods, Ru'Aun Gardens, The Shrine of Ru'Avitau) is the first place the owner wants bots to fight alongside real players. Today, `follow`'s 50-yalm warp and `travel` would take a bot anywhere the leader goes, and nothing stops a bot from trading to a god's ??? or fighting a mob someone else claimed.

## What to do, behind `SKY` (default false; it does nothing unless `ALLIANCE` is also on)
1. **Where it applies.** A bot whose alliance contains a real player (`lookAlliance(...).player`) and whose **follow target** (the alliance's main-party leader, for a bot party leader; their own leader, for the other bots) is in **Hall of the Gods, Ru'Aun Gardens or The Shrine of Ru'Avitau**. Use the zone ids from the server's zone enum; cite them.
2. **Getting in.** The bot reaches the leader with the existing `follow` / `travel` (the zone-in scripts only repair (0,0,0); see the design doc). **No pop trades and no NPC clicks**: never trade to a god ???, and don't click a pincerstone unless the leader is standing within 3 yalms of that stone. If an optional portal cutscene starts on the bot, end it with the existing `finishEvent` (option 0). With `SKY` **off**, a bot in a real player's alliance must **not** warp or `travel` into those three zones. It holds at the zone line, or stays where it is, and logs once per zone `bots: <name> waits outside <zone> (SKY off)`.
3. **Fighting.** Inside those zones, a bot only engages a mob that a **real member of this alliance** is already fighting (claimed by, or targeting, a real player in the alliance). It disengages when that player disengages or the mob's claim moves outside the alliance. A mob claimed by anyone outside the alliance is left alone (the same idea as `leaveForPlayers`). Use the existing combat roles (`bot_combat.cpp`: tank, heal, support, melee) and the existing engage/disengage packets. No new combat code.
4. **Movement.** Followers stay on `follow` / `moveToward`. No new pathing. A bot party leader in Sky never goes back to its old camp or `autoCamp`s (AL already blocks this while a player is present; keep it that way).
5. **Death.** In those zones, a dead bot waits out the existing raise wait (`kRaiseWait`) for a raise, accepts one with the existing raise menu, and otherwise homepoints. After a homepoint it must **not** `travel` back into Sky alone. It only rejoins by following once the alliance leader is reachable again outside Sky, or the owner's player brings it.
6. **Logs.** `bots: <name> follows <leader> into <zone>` once per zone change, `bots: <name> engages <mob> with <player>` once per mob, and a census count line in the style of the others. Character names only.
7. With `SKY` off, or `ALLIANCE` off, behavior is exactly as Job AL left it, apart from step 2's "wait outside", which only applies while `ALLIANCE` is on.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `SKY = false` to `settings/bots.lua.example` right after `ALLIANCE`, with a one-line comment, read with `settingOr`. Leave a comment that Sea will be a separate `SEA` key later (the owner's decision).
- Client packets only. No server internals that skip the client path, and no server changes.
- Real players come first: never claim a mob first in Sky, never trade pop items, and never take a god's spawn.
- Keep tick cost low: at most one zone check per bot per think, and no zone-wide scans (only the alliance walk AL already does).
- Keep the code style. Extend `follow` / the AL code paths rather than duplicating them.
- You cannot compile here; the manager compiles after you. Re-check every call against `/home/cocien/src/server-ref/src` (zone ids, claim/enmity accessors such as `m_OwnerID`, battle-target fields, includes, `const`).
- When done, write `JOB_SK_NOTES.md`: what changed with line numbers, how each rule is met (cite server `file:line`), what you couldn't confirm (for example whether option 0 skips each Ru'Aun portal scene), key-off behaviour, and an M1RV test plan (the player alliance-invites a bot party in Jeuno and goes to Ru'Aun; the bots arrive and don't camp; they fight only the player's mob; they leave an outsider's mob alone; no ??? trades; with SKY off they wait outside).
