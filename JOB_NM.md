# Job NM: natural skills and spell scrolls (fresh start, Job C) (2026-11-27)

This worktree is `grok/job-sync` (sync8 in progress). It has the `FRESH_START` master switch (Job FA). Read `FS_DESIGN.md` (copied here), sections 2 and 4 "Job C", and build Job C as designed:
- A new switch `bots.NATURAL_MAGIC` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`.
- With it on, `prepare` (`bot_gear.cpp`) skips `capAllSkills`, `learnSpells`, `setBlueMagic` and the spell roll loop. Skills rise only through normal skill-ups. Make sure a real skill-up still sends the skill update to the client (see the risk in the design).
- A spell the bot's job and level could cast but that it doesn't know becomes a want for its scroll in `considerWants`. The scroll is bought from the vendor that sells it (`bot_shops_data.h`), walked to like the other shop trips, and used (the scroll item use, as a player does) to learn the spell. Scrolls that come only from drops are a farm want, or wait. Cheapest and most useful first: cures, enfeebles and nukes for the bot's role, within its gil (keep a reserve for gear).
- BLU learns spells only from mobs, like a player. If that's too large to build here, list it in the notes as a gap and keep BLU blocked with a log line.
- Log lines: `bots: <name> wants scroll <spell> (<vendor zone>)`, `bots: <name> learns <spell>`.
- With `NATURAL_MAGIC` and `FRESH_START` off, nothing changes.

Write `JOB_NM_NOTES.md` (file:line, log lines, how to test alone) and `JOB_NM_TEST.json`.

## The owner's decisions
- At go-live every bot (except citizens) starts at level 1 like a player and earns everything the way players do: no grants, no `addItem`, no teleports.
- Items come from vendors, drops, NMs and quests. Bots do not use the AH on Freetail (`AH_ENABLED` stays off there).
- Bots travel like players where the movement switches are on.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
