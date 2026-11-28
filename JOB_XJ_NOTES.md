# JOB_XJ notes

BLU, COR, PUP, DNC, SCH, GEO, and RUN. The switch is `bots.JOB_UNLOCKS_EX` (default false). `FRESH_START` forces it on. `ENABLE_TOAU`, `ENABLE_WOTG`, and `ENABLE_SOA` are only read.

With the switch off, those seven still have no rows in `ju::kSteps`. A key bot that reaches one still logs `has no unlock quest yet`. PLD through SMN are unchanged and stay endgame-only.

## Where

- `bots.h:700` `jobUnlocksExOn`. `bots.h:706` `expansionOpen` / `expansionBlockReason`. `bots.h:1562` `exJobGate` (`endgameBot`, or `bots.POOL_ERRANDS`, or `FRESH_START`).
- `settings/bots.lua.example:118` `JOB_UNLOCKS_EX = false`. The `FRESH_START` comment lists it. `settings/bots.lua` was not edited.
- `bot_job_data.h` `jx::kDoors` and `jx::kSteps`. Kept out of `ju::kSteps` so a switch-off `rowsFor` stays false.
- `bot_mission.cpp:4859` `rowsFor` is true for the seven only while the switch is on.
- `bot_mission.cpp:5391` expansion flag off: block, do not say "not built yet".
- `bot_mission.cpp:5423` door rows until the permit, the feather, or SoA mission 6. Then the job rows.
- `bot_mission.cpp:5602` ferry, maw, or waypoint before the step. Zone lines after that. No `travel()` for those crossings.
- `bot_goals.cpp:233` `unlockHasRunner` for the seven only when the switch is on, the expansion flag is on, and the gate passes.
- `bot_goals.cpp:635` the goal block, and the log, when the flag is off.
- `bot_goals.cpp:754` `jobWant` for a pool bot on an expansion unlock when the gate passes.
- `bot_gear.cpp:931` `ensureLevel` does not grant 16–22 while the switch is on. 1–15 are unchanged.
- `bot_gear.cpp:2046` `takeJob` same rule, and sets `jobWant` for a gated pool bot.
- `bot_ai.cpp:10873` `onJobUnlock` also runs when only `JOB_UNLOCKS_EX` is on.

## Log lines

- `bots: <name> starts the Road to Aht Urhgan` — `bot_mission.cpp:5594`. Once. COR and PUP use this door too.
- `bots: <name> starts Cavernous Maws` — same line. SCH uses this door too.
- `bots: <name> starts Adoulin entry` — same line. RUN uses this door too.
- `bots: <name> unlocked <job>` — `bot_mission.cpp:5338`. Already the unlock line.
- `bots: <name> <job> blocked (ENABLE_TOAU is off)` — `bot_mission.cpp:5395` and `bot_goals.cpp:639`. WotG jobs say `ENABLE_WOTG is off`. SoA jobs say `ENABLE_SOA is off`.
- `bots: <name> SCH blocked (needs manafont, chainspell, astral flow, or azure lore)` — `bot_mission.cpp:5280`. The quest is waiting on that status effect. The ability is not granted.
- `bots: <name> job <job> has no unlock quest yet` — `bot_mission.cpp:5409`. Still the line when the switch is off.

`bots: <name> job quest <step>` (`bot_mission.cpp:5580`) is the per-step line the PLD–SMN runner already prints.

## What the walk does

Packets only. The scripts write the quest log, the key items, and `unlockJob`.

- Boarding permit: Faursel's item path. The trade is the whole beginner list (damselfly worm 537, magicked skull 538, crab apron 539, bloody robe 540, dhalmel saliva 541, rabbit tail 542). One of those does not match the script. The 500000 gil choice is sent only when the bot already has that gil. The million-gil Adoulin skip is never sent.
- Whitegate: Mhaura ferry. Felisa sells the ticket (100 gil). The bot stands in the dock box and ends cutscene 200 only when the Vanadiel hour mod 8 is 4. The ship cutscene 1028 docks at Whitegate. Cutscene 3000 there (Land of Sacred Serpents) is finished so the job trip does not cancel it.
- Past: the Batallia, Rolanberry, or Sauromugue maw, warp option 1, using a `pastMaw` bit the first maw cutscene set. Back the same way.
- Adoulin: Darcia option 1, the Ranguemont fount, the charter, waypoint cutscene 10120 option 1 (the script's setPos into Ceizak), then the zone line into Western Adoulin. Later trips attune Platea Triumphus, trade an earth crystal for 15 kinetic units, and take the waypoint menu (option 100 back to Jeuno, option 1 back to Platea).
- A Vana'diel day wait keeps the job trip. The bot zones once when the script set mustZone (Upper Jeuno from Lower Jeuno, Al Zahbi from Whitegate), then stands until `VanadielUniqueDay` catches the timer.
- BLU quiz: one correct update per tick (2, 6, 9, 12, 13, 18, 21, 24, 26, 30), then 40, then end 50. Aydeewa ends on option 13. Option 7 is never sent.
- COR follows the current script: Ratihb, Mafwahb, Arrapago qm6, Talacca qm1, the rock. No battlefield.
- GEO rests inside the Ceizak locus after the luopan. Homeland soil is the nation's ergon locus. The finish needs a free inventory slot. RUN's reward does too.
- NPC positions are the yaml `at` values. Octavien is `2.444, -11.439, -16.595` in Eastern Adoulin.

## Test alone

One card per job. Main job level 30 on a starting job, that card job still locked. `JOB_UNLOCKS_EX` on, or `FRESH_START` on. `ENABLE_TOAU`, `ENABLE_WOTG`, and `ENABLE_SOA` already 1. A key bot, or a pool bot while `FRESH_START` or `POOL_ERRANDS` is on.

Log, in order: `starts <access chain>`, then `job quest` lines, then `unlocked <job>`. No `has no unlock quest yet` for that job.

Switch left off, same card: `job BLU has no unlock quest yet` (or whichever of the seven), and no `starts` line. A job change still grants 16–22 at level 1.

Switch on, `ENABLE_TOAU` 0, card job BLU: `BLU blocked (ENABLE_TOAU is off)`. Same shape for DNC with `ENABLE_WOTG` and GEO with `ENABLE_SOA`.

SCH on a level-30 starter stops at the manafont line until that character knows Manafont, Chainspell, Astral Flow, or Azure Lore. The other six can finish from level 30. GEO and RUN need a free inventory slot at the last cutscene. A Vana'diel day is about an hour of standing. The ferry waits for the Al Zahbi sailing.

## Review fixes

- Waypoint legs fixed: a ferry, maw, or waypoint leg clears acted, actedAt, talkTries, and looked when its name changes, and a new job step clears talkTries too.
- Aht Urhgan return fixed: from an Aht Urhgan zone to anywhere else the bot takes the Whitegate ferry (Tazhaal, ship zone 47) back to Mhaura, and zones 46 and 47 wait for the ship instead of pathing.
- Locked expansion sub fixed: with JOB_UNLOCKS_EX on, a sub of 16-22 is cleared unless that job is unlocked and has a level, whatever the main job is.
- Platea attune fixed: a job trip in Western Adoulin attunes Platea Triumphus before any other hop.
- Mission fact arrays fixed: tools/build_missions.py writes items[8] and counts[8], and bot_mission_data.h was regenerated.
- BLU quiz fixed: sending the quiz talk resets jobSeq, so a new event 60 starts from the first answer.
- Ferry gil fixed: under 100 gil logs `blocked (ferry ticket needs 100 gil)` once and waits an hour.
- Scholar recast fixed: the one-hour ability is checked on PRecastContainer, and a cooldown logs a wait until it is ready.
- Ceizak wait fixed: outside Ceizak and not zoning, door ceizak logs `blocked (not in Ceizak)` and waits an hour.
- Reward bag fixed: puppet unlock and the rune reward need one free slot, geomancer unlock needs two, or the bot logs a block and waits an hour. GEO and RUN had no check either.
