# Job Z1: what a bot does when it isn't in a party (2026-11-25)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-z1-free-bots`, which has
Job V (party builder), Job Y (camp table: `bot_camps_data.h`, `kCamps`, `matchesTargets`, `campMob`) and today's
gathering and solo code. Server source: `..\freetail-server` (read only).

The owner's direction: **bots that aren't in a party should be crafting, fishing, gathering, or farming appropriate
mobs, to level solo or for crafting materials.** Another job (Z2, a separate branch) is adding fishing and crafting
trips right now, exposed as `startFishing(...)` / `startCrafting(...)` plus per-tick handlers, built like
`startGather`. Do not write fishing or crafting here; leave a clearly marked hook where they plug in (a stub that
returns false, with a comment `// Z2: startFishing` / `// Z2: startCrafting`).

## 1. The activity picker
When a free bot (no party, not a citizen, not recruiting or invited, not in an event, not on a trip) is idle, it picks
one activity and keeps it until that activity ends, at most every few minutes, never every tick. Choices:
- **Solo leveling**: the bot hunts mobs it can beat alone. Today that only happens under `SOLO_BELOW` in starting
  areas. Extend it: any free bot may solo, using `kCamps` rows whose range sits a few levels *under* the bot (solo
  wants easy-to-even mobs: mob level bot-3..bot+1 for most jobs, bot-1..bot+2 for BST/RDM/NIN/BLU/SMN, which solo
  well), and stays out of a camp another party is using (`partiesCamping`). Use `campMob`-style level checks with
  that window. Travel there with the existing `travel`/walk.
- **Farming materials**: if the bot has a wanted material (a field on the Bot: item id; Z2 will set it from a craft
  it couldn't make; until then, pick one at random from the bot's craft's ingredients in `synth_recipes` that drop
  from mobs), find mobs that drop it from the DB (`mob_droplist` joined with `mob_groups` / `mob_spawn_points` as
  this server stores them; check the real schema in `..\freetail-server\sql`) whose level is safe solo (same window
  as above), go to the nearest such zone and hunt them until it has 6-12 of the item, inventory is nearly full, or
  30 minutes pass.
- **Gathering**: the existing HELM trip, but choose a zone that has points of a type the bot has tools for, instead of
  only gathering when a point happens to be in view.
- **Fishing / Crafting**: the Z2 hooks.
- **Looking for a party**: stay in town / at a camp's entrance with the seeking flag Job V uses, for a while.

Weights: from the bot's personality (name hash), job and level, plus need: under 10 mostly solo; a bot whose level
has outgrown every free camp it could solo mostly looks for a party; a bot whose bags are nearly full goes to town
to sell (if the module can sell; if not, note it as missing and skip). Put weights in one table with a comment;
`ACTIVITY_WEIGHTS` in settings can override them. Roughly a third of free bots should be looking for a party at
any time, so Job V can still fill parties.

A party invite always interrupts any activity (finish the current swing/synth/cast, then accept as today).

## 2. Logging
`bots: <name> takes up <activity> (<reason>) at <zone>` when it starts, and `bots: <name> stops <activity>:
<reason>` when it ends. Make it easy to see the spread: once every 10 minutes log a one-line census
`bots: free bots: solo <n>, farm <n>, gather <n>, fish <n>, craft <n>, seeking <n>, idle <n>`.

## 3. Settings (`settings/bots.lua.example`)
`ACTIVITIES = true` (false = today's behaviour), `ACTIVITY_WEIGHTS` (optional table), `FARM_MINUTES = 30`.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `..\freetail-server`, or other folders. No git commands that change anything.
- Do not loosen any existing safety rule (aggro, links, NM avoidance, `pullable`), and do not change party behaviour
  from Jobs V and Y.
- Keep the code style of the files around your change. Keep the per-tick cost low: DB queries only on a pick, cached.
- Write `JOB_Z1_NOTES.md`: what changed and where (file:line), the DB tables/joins you use (with the real column
  names), a test plan for the M1RV test server (log lines, the census, how to force each activity), and an
  "Assumptions" list of everything you did not check in `..\freetail-server`.
