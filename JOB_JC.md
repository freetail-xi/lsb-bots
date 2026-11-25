# Job JC: bots change jobs and level more than one (2026-11-25)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-j-job-change`. Server
source to check calls against: `..\freetail-server` (read only).

The owner chose: **bots change jobs and level other jobs**, instead of adding more bots. Later goal: enough level-75
bots in the right jobs for Dynamis, Einherjar, Sea and Sky (alliances of 18-36), so a bot that has several jobs
levelled is worth much more than one with a single job.

Bots are real characters: `char_jobs` already stores a level per job (`bot_pool.cpp` `jobColumns`,
`jobLevelQueries`). The pool row's `job` is the bot's **home job** (what the roster card says it is).

## 1. A job plan per bot (deterministic, no DB column needed if you can avoid one)
From the bot's name hash, race and home job, give each bot:
- a **support job** for its subjob: the classic pairing for the home job (WARâ†’NIN or SAM... keep a small table:
  tanks WAR/NIN, melee WAR/THF/NIN/SAM, WHM/BLM/SMN/SCHâ†’RDM or WHM/BLM, RDMâ†’WHM/BLM/NIN, BRDâ†’WHM, etc.).
- zero to two **extra jobs** it also plays, weighted to what parties lack most (WHM, RDM, PLD, BRD, NIN) so the pool
  gets more healers/tanks over time. Personality: some bots never change (about 25%), most have one extra, a few two.
Put the table and weights in one place with a comment; settings can override the never-change share.

## 2. Changing job
Find how a real client changes job in the Mog House (the client packet handler for job change in
`..\freetail-server\src\map\packets\c2s\` or `packet_system`, and `CLuaBaseEntity::changeJob` / `charutils`), and do
exactly what that does for a bot: main job, subjob, recast container, stats, spells/abilities, gear re-equip through
`bot_gear.cpp`, `charutils::SaveCharJob` (or whatever persists it), party update packets. Do not invent a shortcut
that skips any of those steps. Say in the notes which server function you mirror, with file:line.

A bot may change only when: in a town or its home city, not in a party, not in an event, not fighting, not on a
gather/citizen routine, and at most once per `JOB_CHANGE_MINUTES` (default 120) of play. Log
`bots: <name> changes job <OLD><lvl>/<sub> -> <NEW><lvl>/<sub> (<reason>)`.

## 3. When it changes
- **Subjob:** once the main job is 18+, the bot keeps its support job set as subjob. If the support job's level is
  under half the main job's, the bot sometimes (chance `JOB_LEVEL_SUB_CHANCE`, default 30%, on a login or a town
  stop) switches to the support job as main to level it, and back once it is at least half.
- **Extra jobs:** sometimes (chance `JOB_LEVEL_EXTRA_CHANCE`, default 15%) on a login or town stop, play an extra job.
- **Party need (most important):** when a recruiting party (Job V's recruit path in `bot_module.cpp`) is missing a
  role (tank, healer, support) and a free bot in range of the band has that role on one of its jobs at a level that
  fits the band, the bot may change to that job before accepting (it must be in a town; otherwise skip it). This
  should be how most healers and tanks get found.
- Otherwise the bot plays its home job.
- A new job starts at level 1: the bot levels it in the starting areas with the existing solo rules
  (`SOLO_BELOW`), same as a new bot. That is intended.

## 4. Settings (`settings/bots.lua.example`)
`JOB_CHANGE = true` (false = today's behaviour), `JOB_CHANGE_MINUTES = 120`, `JOB_LEVEL_SUB_CHANCE = 30`,
`JOB_LEVEL_EXTRA_CHANCE = 15`, `JOB_NEVER_CHANGE_SHARE = 25`.

## 5. Chat
The bot's description in `bot_chat.cpp` / `bot_brain.cpp` already shows the main job and subjob. Add the other levelled
jobs in one short clause ("also WHM 34, NIN 18") so the LLM can say "I can come as WHM". No other prompt changes.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `..\freetail-server`, or other folders. No git commands that change anything. If a DB column is unavoidable, add it
  the way the module already adds/migrates its own tables, and explain why in the notes.
- Keep the code style of the files around your change.
- Write `JOB_JC_NOTES.md`: what changed and where (file:line), the server job-change path you mirror, a test plan for
  the M1RV test server (log lines; SQL to check `char_jobs` and `chars.mjob/sjob` after a change; how to force a
  party-need switch), and an "Assumptions" list of everything you did not check in `..\freetail-server`.
