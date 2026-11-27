# Job DY: bots in Dynamis with a real player's alliance (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the commit the test server runs). Read `JOB_ED_DESIGN.md` section 1 "Dynamis", section 3 (the Dynamis row), section 6 Phase 5, and **section 8 (owner answers: Dynamis is allowed; bots may hold entry items, but the bot holding one must be the raid leader; bots may lot after every real player passes)**. Then read `JOB_SE.md` / `JOB_SE_NOTES.md` (Job SE generalized SK's Sky code into shared event-zone helpers, e.g. `eventZoneOn`) and `JOB_AL_NOTES.md`.

## Scope
Classic Dynamis only: San d'Oria, Bastok, Windurst, Jeuno, Beaucedine, Xarcabard, Valkurm, Buburimu, Qufim, Tavnazia (cite the zone ids). **Not Divergence** (ids 256+, already after-era in this module). How a bot *gets* a Prismatic Hourglass is **out of scope** (an owner decision). This job handles a bot that **already has** the key item, and a bot that doesn't.

## What to do, behind `DYNAMIS` (default false; needs `ALLIANCE`)
1. **Add the Dynamis zones to the shared event-zone helpers** as SE did for Sea, with their own key. `DYNAMIS` off and `ALLIANCE` on: allied bots **wait outside** Dynamis zones (the existing wait-outside rule).
2. **Entry is one character at a time, via Trail Markings** (design doc: `dynamis.lua` 331-408). A bot enters **only** when all of these hold:
   - it's in a real player's alliance (`lookAlliance(...).player`);
   - a real alliance member is already inside that Dynamis zone;
   - it has the **Prismatic Hourglass** key item, plus whatever else that zone's menu requires (level ≥ `DYNA_LEVEL_MIN`, the 24h wait, the zone-specific KIs; read them from the same checks `dynamis.lua` does, or just let the menu open or not open);
   - it's standing at that zone's Trail Markings NPC in the entry zone (follow the leader there with the existing follow, then Talk to the markings with the client packet, and finish the menu with the **entry** option; check which `EndPara` means "enter" in `dynamis.lua`'s `onEventFinish` and cite it).
   A bot **without** the hourglass never talks to the markings and never `travel`s in. If a `travel` or warp does land it inside without the Dynamis status, it finishes cutscene 100 so the server ejects it (`dynamis.lua` 472-490).
3. **Owner's raid-leader rule.** If the hourglass (or any entry or pop item you find in these flows) is held by a bot that is going to *start* the run, that bot must be the **alliance leader**; otherwise it doesn't start it. In classic Dynamis each character enters on their own hourglass, so in practice: a bot never enters *before* a real player is inside, and a bot never creates or leads a run on its own. Document how you applied the rule.
4. **Inside** (design doc section 3, Dynamis row; `dynamis_beastmen.lua` 48-75):
   - Heal and support the alliance (the existing support and cure code). Melee only a mob a **real alliance member has claimed** (the existing event engage rule). Self-defence as SK/SE do.
   - **No job abilities, no weaponskills, and no offensive spells on a mob** in Dynamis zones (they cause beastman procs, which are the players' to choose). Gate this in the existing ability / WS / spell choice paths for event zones, not by adding new combat code.
   - **Never take the killing blow on a time-extension mob** (the extension goes only to the killer, `dynamis.lua` 569-577). Simplest: in Dynamis, a bot disengages from a mob that is a time-extension or mega-boss mob (find how the zone's IDs.lua / mob scripts mark them, and cite it) once its HP is below a safe threshold (e.g. 25%), so a real player lands the kill. If you can't identify those mobs reliably, disengage from every mob below 25% HP in Dynamis and say so in the notes.
   - Loot: LOOT_PASS / LOOT_AFTER_PASS already apply. Currency isn't sellable, so bots won't lot it. Confirm that's what happens.
5. **Death:** the existing raise wait, then homepoint. After a homepoint, no re-entry (the existing event hold).
6. Logs: `bots: <name> enters Dynamis-<zone> with <player>`, `bots: <name> waits outside Dynamis (no hourglass)`, `bots: <name> leaves <mob> for <player> (time extension)`. Add counts to the events census line.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `DYNAMIS = false` to `settings/bots.lua.example` after `SEA`, with a one-line comment, read with `settingOr`.
- Client packets only. **Don't grant key items** or call server internals that skip the client path. No server changes.
- Real players come first: never claim first, never proc, never take a time extension, never lot what a player wants.
- Keep tick cost low: no new zone scans. HP checks only on the bot's current target.
- Keep the code style. Extend the shared event helpers; don't duplicate them.
- You cannot compile here; the manager compiles after you. Re-check every call against `/home/cocien/src/server-ref/src` and `/home/cocien/src/server-ref/scripts` (zone ids, the KI id for the Prismatic Hourglass, NPC names, event ids, `EndPara` values, mob identification).
- When done, write `JOB_DY_NOTES.md`: what changed with line numbers; the entry flow with server `file:line`; how the no-proc and no-time-extension rules are enforced and what you couldn't confirm; key-off behaviour (SKY, SEA and DYNAMIS in combination); the open owner question (how bots get hourglasses); and an M1RV test plan (no hourglass: waits outside, an accidental entry is ejected; with the hourglass (a GM gives it): enters after the player, cures, no WS/JA/nukes, backs off low-HP time-extension mobs, passes coins).
