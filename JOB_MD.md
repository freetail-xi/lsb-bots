# Job MD: missions stage (d), BCNM register, fight, win (MISSION_BCNM) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`.

Build **stage (d) of `MR_DESIGN.md`** (section 8 (d), and section 6 "Fights") on top of stages (a)–(c), which are already in this tree. Read `JOB_MS_NOTES.md`, `JOB_MB_NOTES.md` and `JOB_MC_NOTES.md` first (the Ghelsba entry packet in (a) is the pattern to generalize; (c) stops each 2-3 leg at its BCNM step: pick up from there).

## What to build
- Generalize the battlefield registration from (a): the party leader registers at the burning circle with the client packet, members enter with the existing `followIn` once the leader is inside, and the party fights with the existing combat code. Cover every BCNM a key bot needs for **ranks 2–3** (2-3's fights in each foreign nation, per MR_DESIGN section 6), and make the table generic, so stage (e) can add 3-x to 5-2 (Shadow Lord) with data only.
- The win cutscene (32001 or the content's) is finished with the option the content's `onEventFinishWin` actually reads (cite it). A loss: everyone leaves through the normal exit, logs `bots: <party> lost <bcnm>`, rests, and retries at most twice per hour.
- Entry rules: every member must meet the battlefield's entry condition (mission status, key item, level cap). A member who doesn't waits outside; the party never enters short of the minimum.
- **Real players first:** never register while a real player's party is registering at or inside that circle's battlefields, and never take the last free battlefield instance while a real player is within 20 yalms of the circle.
- Items: anything a fight needs (an orb, a key item) comes the way players get it, through the existing mission steps; no grants.
- **Travel note:** today `travel` moves bots instantly (JOB_MX_NOTES.md section 2). Use the existing movement as it is; the owner hasn't decided whether bots should walk or ride, so don't change it.
- Log: `bots: <leader> registers <bcnm>`, `bots: <party> won <bcnm>`, `bots: <party> lost <bcnm>`.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `MISSION_BCNM = false` to `settings/bots.lua.example` (one-line comment); it needs `MISSIONS`.
- Bots act only through client packets. Reading battlefield state is fine; writing it is not.
- Keep tick cost low: no per-tick zone scans; battlefield checks only while a bot is at the circle.
- Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_MD_NOTES.md` (changes with line numbers; every BCNM covered, with its entry packet/menu/option and `file:line`; key-off behaviour; what you couldn't confirm) and **`JOB_MD_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps for a key-bot party registering, winning and the mission advancing.
