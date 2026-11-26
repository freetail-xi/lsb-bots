# Job SE: bots follow a real player's alliance into Sea (Al'Taieu) (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref` (the commit the test server runs). Read `JOB_ED_DESIGN.md` section 1 "Sea", section 3 (the Sea row), and section 8 (owner answer 4: **Sea has its own switch, enabled after Sky is proven**). Then read `JOB_SK.md` and `JOB_SK_NOTES.md` **carefully**: Job SK (already here) built Sky, and this job extends the same code to Sea. Also note the SK reviewer change at the end of `JOB_SK_NOTES.md` (self-defence is kept).

## What to do, behind `SEA` (default false; it does nothing unless `ALLIANCE` is on)
1. **Generalize, don't copy.** Wherever SK checks `skyOn()` and `skyZone(zone)`, make the rule "this zone is an allowed event zone": Sky zones when `SKY` is on, and Sea zones (**Al'Taieu, Grand Palace of Hu'Xzoi, The Garden of Ru'Hmet**; cite their ids in the server zone enum) when `SEA` is on. One helper (e.g. `eventZoneOn(zone)`), one "wait outside" rule, one follow log, one engage rule, and one homepoint hold, all shared by both. **With `SEA` off, Sky behaves exactly as SK left it**, and with `SKY` off, Sea works independently.
2. **Sea-only refusals** (from the design doc, with `file:line`):
   - Never trade to the Jailer of Love ??? (`qm_jailer_of_love`) or any other ??? in those zones.
   - Never click the Limbus Swirling Vortex, the Ru'Hmet Dawn door, or the Brand door. Those stay the player's click.
   - Floor teleporters in Hu'Xzoi and Ru'Hmet are optional cutscenes. A bot doesn't play them. It reaches the leader with the existing `follow` / `travel` once the leader has arrived, and ends any optional scene that starts on it with `finishEvent` option 0 (as SK does).
   - The Auroral Updraft and the Dimensional Portals inside Al'Taieu are optional cutscenes back out. Never click them, and end any that start with option 0.
3. **Absolute Virtue.** A bot never engages Absolute Virtue (or the Jailer it spawns from) unless a real alliance member is already fighting it, which is the SK engage rule anyway. Make sure the self-defence pick from SK can't start that fight either: if AV aggroes a bot, the bot disengages and moves back toward its follow target instead of fighting. (AV claims the highest-enmity member; the design doc cites `Jailer_of_Love.lua` 321-361.)
4. **Logs and census.** Reuse SK's lines with the zone name. The census line counts Sky and Sea separately, e.g. `bots: events: sky follows X engages Y waits Z; sea follows ...`.
5. With `SEA` off, a bot in a real player's alliance **waits outside** the Sea zones, exactly as SK does for Sky with `SKY` off.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `SEA = false` to `settings/bots.lua.example` right after `SKY`, with a one-line comment (and remove SK's "Sea later" placeholder comment), read with `settingOr`.
- Client packets only. No server internals that skip the client path, and no server changes.
- Real players come first. Keep tick cost low: no new zone scans beyond what SK already does.
- Keep the code style, and refactor SK's Sky-only helpers into shared ones rather than duplicating them.
- You cannot compile here; the manager compiles after you. Re-check every call against `/home/cocien/src/server-ref/src` (zone ids, NPC names, mob names, includes, `const`).
- When done, write `JOB_SE_NOTES.md`: what changed with line numbers, the refactor from SK (old names → new names), how each refusal is met (cite server `file:line`), what you couldn't confirm, key-off behaviour (with SKY and SEA on or off in every combination), and an M1RV test plan (Sky still works with SEA off; Sea follow with SEA on; wait outside with SEA off; no ??? trades or vortex/door clicks; AV is never started by a bot).
