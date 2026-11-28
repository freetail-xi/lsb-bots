# Job BL: Blue Mages learn blue magic from mobs (2026-11-28)

This worktree is sync11 (`269b675`). With `NATURAL_MAGIC` (Job NM), and so with `FRESH_START`, a BLU logs `bots: <name> blue magic waits on a mob` and learns nothing. The owner's rule is that bots get everything the way players do, so a BLU learns a blue spell by defeating a mob that uses it, the player way.

Build, behind `NATURAL_MAGIC` (no new switch needed; add `BLUE_LEARN` default true under it if you want a separate off):
1. Read the server's blue-magic learning (`/home/cocien/src/server-grokbuild`, read only: the BLU learn chance on a kill where the mob used the ability, the level and skill requirements, `blueutils`, the spell→mob-skill map, the set-points equip rules).
2. The BLU's plan picks the spells it wants next for its level and role (damage, cures such as Pollen and Wild Carrot, buffs), finds a camp or zone whose mobs use them at a level the bot can kill (soloing or in its party's camp), and hunts there as a farm-style activity until the spell is learned or a time limit passes. A BLU in a party only learns from what the party kills, and never drags the party.
3. Set spells the way a player does (`setBlueMagic` is skipped under NATURAL_MAGIC): equip learned spells within its set points and level, re-planned on level-up.
4. Log: `bots: <name> wants blue <spell> (from <mob family> in <zone>)`, `bots: <name> learns blue <spell>`, `bots: <name> sets blue <n> spells (<points>/<max>)`.
5. Keep it cheap per tick (the soak is at about 100 ms per tick with 400+ bots).

Write `JOB_BL_NOTES.md` (file:line, log lines, how to test alone on the test server) and `JOB_BL_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree (`/home/cocien/src/server-grokbuild`) are read only.** Never edit them. Freetail takes server changes as modules only; if something truly needs core, write `SERVER_PATCH.diff` here and say so.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
