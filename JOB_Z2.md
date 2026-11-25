# Job Z2: free bots fish and craft (2026-11-25)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-z2-fish-craft`. Server
source to check calls against: `..\freetail-server` (read only).

The owner's direction: **bots that aren't in a party should be crafting, fishing, gathering, or farming mobs** (to
level solo, or for crafting materials). Gathering (HELM points, `bot_ai.cpp` ~1362-1680) and solo hunting under
`SOLO_BELOW` already exist. This job adds **fishing** and **crafting** as two more trips, built the way gathering is
(a trip struct on the bot, start/on-trip/stop functions, a reason logged on stop, a rest timer after). A later job
(Z1) adds the picker that chooses between all activities and farming for materials, so here just expose each as
`startFishing(...) -> bool` / `startCrafting(...) -> bool` plus their per-tick handlers, and wire them in where
`startGather` is tried today, behind their own chance settings, so they can be tested now.

Everything comes from the server's own data. Read it from the DB at runtime (cache once at startup):
- Fishing: `sql/fishing_zone.sql`, `fishing_area.sql`, `fishing_catch.sql`, `fishing_fish.sql`, `fishing_rod.sql`,
  `fishing_bait.sql`, `fishing_group.sql`. The server's fishing code: `..\freetail-server\src\map\utils\fishingutils.*`
  and the client packets it handles (find them: cast, the fishing minigame result, stop).
- Crafting: `sql/synth_recipes.sql` (skill columns Wood..Cook, Crystal, Ingredient1-8), the client packet
  `src/map/packets/c2s/0x096_combine_ask.*` and `synthutils`. Craft skill per character in `char_skills`
  (or wherever this server keeps it; check).

## 1. Fishing trip
- Where: a fishing area in the bot's current zone (or a zone next to it, V's neighbour list), from `fishing_area`.
  Walk to a point at the water's edge inside that area. If the zone has no area, the trip does not start.
- Gear: needs a rod and bait it can use (`fishing_rod`, `fishing_bait`). If it has none, it does not start (a later
  job handles buying). Say so in the log.
- Fish exactly the way a client does: same packets, same order, same timing a careful player would have (the
  server's anti-bot checks, if any, must not be bypassed; if the server needs a minigame result, send a plausible
  one with human-like delay and a success rate that depends on skill vs fish level, never always perfect).
- Stop on: 10-20 casts (random), 15 minutes, no bait, rod broken, fewer than 3 free slots, aggro / attacked, a
  party invite, a real player talking to it. Keep the catch.
- Log: `bots: <name> goes fishing at <zone> (<area>)`, each catch `bots: <name> caught <item>`, and the stop reason.

## 2. Crafting trip
- Each bot has one main craft and maybe a second, from its name hash and home job (e.g. WAR/PLD smithing, WHM/BLM
  alchemy or clothcraft, RNG woodworking, THF goldsmithing, cooks anywhere), a small table with a comment.
- Where: in a town (any city zone), standing near the craft's guild if this server's data gives its zone, otherwise
  anywhere in town.
- What: recipes from `synth_recipes` for that craft whose main skill cap is within the bot's skill +0..+10 (the
  normal "skill-up" band), whose crystal and every ingredient are in the bot's inventory right now. If none can be
  made, the trip does not start and the bot remembers the cheapest missing ingredient (store item id on the Bot; Z1
  will farm it). Log that item.
- Synthesize the way a client does (0x096 packet path, the crystal + ingredients, wait for the result like a player,
  a few seconds between synths). Stop on: 5-12 synths, no materials, inventory full, a party invite, a player
  talking, 15 minutes.
- Log each synth result (`NQ`/`HQ`/`break`, and any skill-up).

## 3. Settings (`settings/bots.lua.example`)
`FISH_CHANCE = 10`, `CRAFT_CHANCE = 10` (percent, like `GATHER_CHANCE`), both 0 = off.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder (a new `bot_trade.cpp` for fishing and
  crafting is fine; add it to the build list the module uses). Never edit `bot_camps_data.h`, `..\freetail-server`,
  or other folders. No git commands that change anything.
- Keep the code style of the files around your change.
- Write `JOB_Z2_NOTES.md`: what changed and where (file:line), the server functions/packets you mirror (file:line), a
  test plan for the M1RV test server (SQL to give a bot a rod/bait and crystals/ingredients; log lines to expect), and
  an "Assumptions" list of everything you did not check in `..\freetail-server`.
