# Job NP: spend the server's effort where the real players are

Base: `grok/job-sync` at sync33 (57e2b66). Work only in this worktree. LV and BM work in `bot_ai.cpp`, so keep this job's changes in the module tick loop (`bot_module.cpp`), `bot_pool.cpp`, `bots.h` and the path budget where you can.

## Background

Owner's direction (Dec 1):

- More bots online while real players are on, fewer while the server is empty.
- Bots away from players still quest and level on their own.
- Most of the tick goes to the bots where the players are, until the hardware can run every bot at full rate.

The test server runs one map with `KEEP_ONLINE` true. `MAX_ONLINE` was just lowered from 921 to 400 by hand, because at about 850 online the worst minute tick was about 500 ms (avg 41). Cohorts, Sages, pilots, shell leaders and citizens sit beside the cap.

Existing pieces:

- `QUIET_ZONES` drops position packets in zones with no real player (`bot_module.cpp` `drainIfQuiet`, `occupied`).
- `PATH_BUDGET_MS` is one shared navmesh budget per tick.
- `tickprof` spans.
- `wanted` / `kPresenceInterval` / `LOGOUT_GRACE` tell whether a real player is on.
- The over-cap drop and the balance pass (`BOTS_PER_PLAYER_ZONE`).

## Do

All new behaviour goes behind settings that default off, read with `settingOr`. With them off, the server behaves exactly as now.

1. **Two caps.** Add `EMPTY_MAX_ONLINE` (default 0, meaning off: use `MAX_ONLINE` as now).
   - When `KEEP_ONLINE` holds the pool with no real player on (past `LOGOUT_GRACE`), the pool cap is `EMPTY_MAX_ONLINE`.
   - When a real player is on, it's `MAX_ONLINE`.
   - Going down uses the existing over-cap drop, spread out so it's never a mass logout in one tick.
   - Going up uses the normal login pace (`LOGIN_INTERVAL`).
   - Log one line on each switch: `bots: pool cap 400 -> 900 (player on)`.
   - Both caps go through `localOnlineCap()`, so split mode keeps its share rule.
2. **Lower think rate away from players.** Add `AWAY_THINK_EVERY` (default 1, meaning off).
   - A bot in a zone with no real player calls `think()` only every N ticks, staggered by charId so the load spreads evenly.
   - A bot in a player's zone, in a real player's party, helping one (help row, `helpMob`, raise call), a Sage, or a pilot with a decision pending always thinks every tick.
   - An engaged bot away from players thinks every `min(N, 2)` ticks, so fights still finish sensibly. The core AI keeps auto-attacking on its own.
   - Skipped ticks still do what a skipped think already must: drain packets (`drainIfQuiet`), session end, logout queue, zone-in.
   - Check every wall-clock timer `think()` relies on. Anything that counts ticks instead of time must still behave when think runs every N ticks. List each one you checked in the notes.
3. **Path budget priority.** With `PATH_BUDGET_MS` set, bots in player zones get their navmesh queries first in the tick. Away bots use what's left, and a deferred query just waits as it already does.
4. **Measure.** Add one tickprof split, "near" vs "away" think time, to the existing minute line or a sibling line, so the manager can see where the tick goes.
5. **Scaling advice.** From the code and the tick numbers above, estimate what `MAX_ONLINE`, `EMPTY_MAX_ONLINE` and `AWAY_THINK_EVERY` the test server could run, with reasoning. The manager decides; don't edit `settings/bots.lua`.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` and follow it.
- Bots act only through client packets. Real players come first. No grants, no teleports.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with `build_worktree` until BUILD OK, self-review twice (/review-bugbot and bot-reviewer), fix, and build again.

## Deliverables

- The code changes.
- `JOB_NP_NOTES.md`, with:
  - each setting, its default and what to set on the test server;
  - the list of timers checked;
  - what you couldn't verify;
  - "Self-review".
- The log lines to watch after install.
