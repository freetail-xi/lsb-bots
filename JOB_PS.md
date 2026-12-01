# Job PS: three loose ends from the Nov 29–30 test-server sessions

Base: `grok/job-sync` at e433305 (the test server's sync32). Work only in this worktree.

## 1. Linkshell ids for pearls equipped after login

- **Background:** sync30 (`bot_module.cpp`, right after the bot's `accounts_sessions` row is created) copies `PLinkshell1/2` and the rank into `linkshellid1/2` / `linkshellrank1/2`. LoadChar runs before that row exists, so the core's `CLinkshell::AddMember` UPDATE hit nothing.
- **The gap:** on the test server, 210 online bots wear a pearl but only 164 have a session linkshellid. The rest most likely got or equipped their pearl after login, through `equipPearl` in `bot_linkshell.cpp`, which calls `linkshell::AddOnlineMember`.
- **Do:**
  - Find every path where a bot's `PLinkshell1/2` changes after login: `equipPearl`, the Wanderers/Keystone/Yamato/Famiglia/Harem/Sage pearls, `retryCohortPearl`, and any unequip or replace.
  - Make the session row match each time. Prefer one small helper, `syncSessionLinkshells(PChar)`, called after a bind or unbind succeeds. It writes both slots in one UPDATE, only when the values changed, so it's no per-tick DB cost.
  - Check whether any path binds a pearl without `AddOnlineMember`, and fix that too.
- **Check:** log one line per bot the first time its session ids are synced after login ("bots: X linkshell session 6/0"). Note in JOB_PS_NOTES.md how many bots you expect to still be missing, and why.

## 2. Always-online bots still need a real player

- **Background:** Sages (`loginSage`), piloted bots (`pilotNamed`, the `nextPilotLogin_` block) and shell leaders (`nextLeaderLogin_`) log in beside the cap in `bot_module.cpp`.
- **The problem:** after the sync32 start, ticks began before any real player was on.
- **Do:**
  - Find out why, and confirm each of those three login blocks is gated on `wanted`, the same "a real player is on" condition the pool uses.
  - Make sure the empty-server logout (`LogoutWhy::Empty` / drain) still logs Sages, pilots and leaders out. The rotation and over-cap exemptions are for while players are on, not for an empty server.
  - Report what actually started the ticks (it may be Ddd, the headless tester, or something else); don't guess.

## 3. "Seeking (town)" that never walks to its town

- **Background:** `startSeeking` (`bot_ai.cpp`) sets `activitySpot` to the nation town's stand for a bot outside town, with reason "town".
- **The problem:** on the test server, a level-5 bot logged "takes up seeking (town) at Bastok Markets" and then stood in South Gustaberg for 37 minutes. Under 10 that path is now closed: sync30 sets seeking to 0 below 10. The same walk may still fail for 10+.
- **Do:**
  - Read `runSeeking` and the activity walk.
  - Find why a Seeking bot whose spot is in another zone doesn't move. Candidates: the empty-zone idle stand, a hop-cap hold, `activityOwns`, or `SOLO_BELOW` / starter-area rules.
  - Fix it so a seeking bot outside its town walks there through the existing route (`routeToZone` / `MOVE_FREE`), or drops the Seeking activity with a log line when no route exists.
  - No new movement paths.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` (also in `.cursor/rules/`) and follow it.
- Every behaviour change that isn't a plain bug fix goes behind its own setting, default false, read with `settingOr`. All three items above are bug fixes, so no new settings are expected; say so in the notes if you add one.
- Bots act only through client packets. Real players come first. No grants, no silent teleports. Keep tick cost low.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with the `build_worktree` tool until BUILD OK, then self-review twice (/review-bugbot and the bot-reviewer subagent), fix, and build again.

## Deliverables

- The code changes.
- `JOB_PS_NOTES.md`: what you found for each item, with file:line references, what you changed, what you couldn't verify, and a "Self-review" section.
- `JOB_PS_TEST.json` in the vana-tester plan format, if any item can be checked from a client. Otherwise say in the notes that the check is from the server log, and list the log lines to look for.
