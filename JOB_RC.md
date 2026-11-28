# Job RC: a party can choose a camp on another map process (scaling B2) (2026-11-28)

This worktree is `grok/job-sync` (bad619f). Read `SPL_PLAN.md` (copied here), section 4 and section 6 item 7: "B2's pass lines need a module that can pick a remote camp. This tree still cannot (`bot_ai.cpp:2832`)." Also read `SCALE_DESIGN.md` section 3 ("Job W handoff", the gap the B2 test checks) and `JOB_W_NOTES.md`, `JOB_SB3_NOTES.md`, `JOB_LF_NOTES.md`.

Build, in split mode only (`splitMode()` true; with one map nothing changes):
1. The camp choice (`autoCamp`, `pickCamp`, the camp table) may pick a camp whose zone is served by another map process, when that camp is the best fit and the local ones aren't. Use `zoneLocal()` to tell, and keep a preference for local camps (a cost, not a ban).
2. Heading out to a remote camp: the leader and members go the player way (walk zone lines, Home Point, and so on) to the zone line into the remote zone, then hand off as a party: each member's handoff row, the same `partyid` kept, the leader first or the whole party together, as the W notes design. Members arrive on the other process still in the party, and the leader-away line (`bot_ai.cpp` ~8563 in older trees) doesn't fire for a camp handoff.
3. Log lines: `bots: party <leader> heads to remote camp <zone> (map <port>)`, `bots: <name> handed to map <port>` (existing), `bots: party <leader> arrived at <zone> (<n>/<m> members, partyid <id>)`.
4. Keep the LF/WD handoff guards: no handoff while the zone pass may hold a bot.

Write `JOB_RC_NOTES.md` (file:line, log lines, and the exact B2 check from `SPL_PLAN.md` section 4 that this makes possible).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.** Freetail takes server changes as modules only.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors.
