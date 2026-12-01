# Job LV: why bots level so slowly after the fresh start

Base: `grok/job-sync` at sync33 (57e2b66). Work only in this worktree.

## Background

The test server ran a fresh start at 00:48 Nov 30: every pool bot was reset to level 1. After about 35 hours, the 826 online bots stood at:

| Level | Bots |
| --- | --- |
| 0–4 | 524 |
| 5–9 | 272 |
| 10–14 | 30 |

The highest pool bot is level 10.

Under 10 a bot solos by rule: no LFP and no bot parties (owner, Nov 30; `SOLO_BELOW` / `formParties` uses `max(soloBelow, 10)`). That rule stays.

The owner wants this in two steps:
- **(A)** find bots that are stuck, not just slow, and fix them;
- **(C)** then make solo levelling from 1 to 10 faster within the rules: better camp picks, less town and idle time.

The test server keeps every bot online with no player on (`KEEP_ONLINE` true).

## Do

1. **Measure from the test server's `map-server.log` since Nov 30 01:08.** For a sample of at least 30 bots across levels 1–9, work out how many minutes went to:
   - fighting;
   - walking to a camp;
   - standing in a camp with no target;
   - town, shopping or activities (seeking, fishing, gathering, crafting);
   - sitting or resting;
   - zone loops;
   - dying and homepoint.

   Count level-ups per bot per hour. Name the biggest sinks with log lines as evidence.
2. **(A) Stuck bots.** Find any bot that hasn't gained a level in 6+ hours while online. For each pattern, give the file:line cause and fix it as a plain bug fix. Look at:
   - camps with no mobs of the right level;
   - camps the bot can't reach;
   - repeated deaths at the same camp;
   - bots that spend all their time on activities;
   - the starter yank (`goes to X to level`) fighting with other activities;
   - homepoint loops.
3. **(C) Faster solo levelling, 1–10.** Change only what the measurements show matters, for example:
   - limit non-combat activities below 10;
   - pick closer camps or ones with more mobs;
   - shorten rest thresholds;
   - pull more efficiently, for example the next mob while at high HP.

   Anything that isn't a plain bug fix goes behind its own setting, default false, read with `settingOr`, and is named in the notes (the manager turns them on for the test server).
4. **Keep the rules.** Bots act only through client packets. No exp grants, no level grants, no teleports. Real players come first. Keep tick cost low.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` (also in `.cursor/rules/`) and follow it.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with the `build_worktree` tool until BUILD OK, then self-review twice (/review-bugbot and the bot-reviewer subagent), fix, and build again.

## Deliverables

- The code changes.
- `JOB_LV_NOTES.md`, with:
  - the time breakdown table;
  - stuck patterns, with log evidence and file:line causes;
  - what you changed;
  - the new settings and what to turn on;
  - what you couldn't verify;
  - a "Self-review" section.
- The server-log lines to watch after install, listed in the notes.
