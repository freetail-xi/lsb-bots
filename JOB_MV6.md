# Job MV6: travel stage 6, the rest: chocobos and outposts (2026-11-28)

This worktree is `grok/job-sync` (3029ea1). Read `MV_DESIGN.md` (copied here), section 1 ("Chocobo price and where the rental zones", "Outpost fee and level") and section 4 **Stage 6 — `bots.MOVE_SERVICES`**. Ferries and airships are already built (`MOVE_SHIPS`, Jobs RT/RB/PX). Build the remaining services behind `bots.MOVE_SERVICES` (default false, in `settings/bots.lua.example`, forced on by `FRESH_START`):
1. **Chocobo rental.** A route may rent a chocobo at a stable the bot is at or passes (the real rental NPC event and its price, read from the server scripts such as `rental_chocobo.lua`), ride through the zones a chocobo can enter (never into a no-mount line: the planner must not offer it), and dismount when it expires or at the goal. **Chocobo's Wounds** (the licence quest) runs once through the mission runner when the bot is level 20 or more and a route wanted a chocobo. No licence is granted.
2. **Outposts.** A route may pay an outpost teleporter the bot has unlocked (the outpost bit set the player way; conquest region control and the fee and level rules in the server scripts). Bots unlock outposts by visiting them as players do.
3. Costs go into the route planner as edges, like the warps and rides, with the hop cap and the plan budget. Waiting at a stable is a clock compare, not a mesh query.
4. Log: `bots: <name> rents a chocobo at <zone>`, `bots: <name> dismounts (<reason>)`, `bots: <name> takes the <outpost> teleporter`, `bots: <name> earns a chocobo licence`.
5. With the switch off, nothing changes.

Write `JOB_MV6_NOTES.md` (file:line, log lines, how to test alone) and `JOB_MV6_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Freetail takes server changes as modules only.
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
- No grants and no silent teleports. Never keep a `const char*` into a `std::string` owned by a walk or trip (use the static trip-name literals that RC added).
