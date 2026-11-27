# Job ME: missions stage (e), 3-1 to 5-2, reaching nation rank 6 (MISSION_TO_RANK6) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail, aeb5fc5b2b, with LSB's YAML enums: use `xi::Container`, `xi::TargetType` and so on, as the rest of this tree now does; see `JOB_PORT_NOTES.md`).

Build **stage (e) of `MR_DESIGN.md`** (section 8 (e)) on top of stages (a)–(d), which are in this tree. Read `JOB_MS_NOTES.md`, `JOB_MB_NOTES.md`, `JOB_MC_NOTES.md` and `JOB_MD_NOTES.md` first. Stage (d) made BCNMs data-driven, so add 3-x to 5-2 fights (Shadow Lord included) as data plus whatever step kinds are missing.

## Owner rules
- Bots get every item the way players do (NM drops, gathering, quests, vendors that really sell it). No grants.
- Movement: use the existing movement as it is (`travel`, or the `MOVE_MISSIONS` route if that job lands; don't depend on it).
- Upstream fixed "San d'Oria rank 6 dialogue" (Kipling, in the server tree since 837015797f): read the current scripts, not the old design text, where they differ.
- Magicite / Qulun Dome: if the door blocks the Aurastone without Mysteries of Beadeaux I and II, **stop at that step and log `bots: <name> mission blocked: Qulun Dome door (needs Beadeaux quests)`**. Those quests are a later job, pending the owner's answer.
- Rank 6 is the goal. Stop after 5-2 completes (leave any Zilart mission alone).

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MISSION_TO_RANK6 = false` to `settings/bots.lua.example` (one-line comment); it needs `MISSIONS`, `MISSION_RANK`, `MISSION_ABROAD` and `MISSION_BCNM`.
- Bots act only through client packets. Real players come first (NPCs, NMs, battlefields). Keep tick cost low.
- Code in `bot_mission.cpp` and its data/generator; small hooks only.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_ME_NOTES.md` (each mission's steps, items and fights with `file:line`; what's blocked and why; key-off behaviour) and **`JOB_ME_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key bot completing 5-2 (`mission complete <nation> …`) and logging rank 6.
