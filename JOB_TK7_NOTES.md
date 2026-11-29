# Job TK7 notes

`checks` and `mob` were the same walk counted twice, plus a smaller amount of per-bot settings and hunt work. The walk is still once per zone per tick. It no longer resolves a battle target or dynamic-casts death state for a mob that is not in a fight. Hunts and camp picks that reject the dead read the live list from that walk. Settings used on the tick are kept for the tick.

Behaviour a player could see is the same, except a mob that spawns after the zone's walk is missing from a hunt, camp, or pull pick until the next tick (400 ms). That is the delay the hot list already has. `farmIndex`, `crowdSnap`, and the pull "what kinds live here" name scan still see every definition, including the dead.

## Minute line

`TICK_PROFILE` still prints the old buckets. `checks` now has four pieces in parentheses:

`checks {:.1f} (gate {:.1f} struck {:.1f} stand {:.1f} late {:.1f})`

`gate`, `struck`, `stand`, and `late` do not take the cover, so `body` still includes them and stays comparable with the old minute line. `checks` still includes that time. Nested spans of the same part count once. The zone walk is a `Mob` span inside `struck` when this bot is the first to ask, so that time is in `checks`, `struck`, and `mob`.

| Bucket | What it clocks |
| --- | --- |
| gate | `recruitFor`, `activityOwns`, the citizen trip, and the starter route (`bot_ai.cpp:14984`) |
| struck | `underAttack` (`bot_ai.cpp:8882`), including `mobTargetsChar` and the zone's one mob walk when this bot is first (`bot_ai.cpp:14993`) |
| stand | the early idle stand, and the endgame switches that can refuse it (`bot_ai.cpp:14998`) |
| late | the second idle stand, after the walks (`bot_ai.cpp:15489`) |

The minute line is `bot_module.cpp:1282`.

## Costs and fixes

Estimates are at about 1,000 bots, from the soak numbers in the job (checks 7.1–8.9 ms, mob 8.1–9.8 ms) and from what each call does. They are not a new soak.

### Zone fill — `bot_ai.cpp:272` (`absorbZoneMob`), walked from `bots.h:949`

This is the `mob` bucket and most of `checks`. The first `profiledMobs` of a zone walks every mob definition (`ForEachMob` on the zone's full map, spawned and not). The old pass called `isAlive()` (up to two `dynamic_cast`s once HP and status look spawned) and `GetBattleTarget()` (a zone lookup) per definition, then `IsEngaged()`. About 40 occupied zones times a few hundred definitions is the ~7–9 ms. It sat inside `underAttack`, so the same time was in `checks` and in `mob`. Moving the walk out of `checks` would not make the tick shorter.

Fix: one pass records the full list, the live list, the hot list, the closest-target map, and the engaged set. A mob with no HP or status `Disappear` is not resolved. `GetBattleTarget()` and `isAlive()` run only when the mob already has a battle target, Attack animation, a claim, or call for help. `IsEngaged()` is `animation == Attack` (`ai_container.cpp`), so the engaged set matches the old insert. The vectors are cleared in place, so a zone keeps its capacity.

Expect `mob` around 2–3 ms (the definition walk remains; the casts and lookups do not) and `checks` down by about the same. `struck` is where the next soak shows what is left of that walk.

### Settings per tick — `bots.h:63`, `bots.h:94`, `bots.h:125`; opened in `bot_module.cpp:1249`

`settings::get` was already cached by key. `settingOr` still hashed the settings map and then `get`, twice, on every call. A think does that for a few dozen keys. At 1,000 bots that is on the order of 1–2 ms across the tick, and a fraction of it is inside `checks` (`activitiesOn` at `bot_ai.cpp:4930`, the endgame switches on the idle stand).

Fix: `beginSettingTick` / `endSettingTick` around the module tick. The first read of a key that is present this tick is stored; later reads compare the generation. A missing key is not stored, so two callers keep their own defaults. Composed switches (`quietZonesOn`, `missionsOn`, `hourglassOn`, `playerLeeway`, `soloBelowLevel`, and the other on/off getters wrapped the same way) compute once per tick. The generation only increases: `endSettingTick` clears the published number and the next begin copies the next count, so a reload is seen on the next tick. Within the tick the first read of a present key wins, which is inside the one-second allowance. `TICK_PROFILE` itself is read once before the cache opens, so turning the profile on still takes effect this tick. The cache stays up through the minute log, then the destructor closes it.

Expect a few tenths of a millisecond to about 1 ms off the tick, mostly outside `checks`. `gate` and `stand` are where the checks piece of it shows up.

### Live list instead of every definition — `bots.h:1016`

Hunts and camp picks reject the dead and the unspawned, but they walked the stored full list (every definition the one walk saw). A pile-up of about 100 hunts in a tick, each stepping ~250 dead definitions and calling `isDead()`, is a couple of milliseconds. Ten hunts is a small fraction of that. That time was in the hunt and camp work, not in the `mob` span (the span is only `ForEachMob`).

Fix: `snapshotLive` is the mobs that had HP and were not disappeared when the zone was walked. Callers that already reject the dead use it, and they test distance (squared) and level before `isDead()` / `leaveForPlayers`:

- `huntTarget` `bot_ai.cpp:2458`
- `noteSeen` `bot_ai.cpp:3638`
- party camp spot walk `bot_ai.cpp:3778`
- `pickSoloCamp` `bot_ai.cpp:5194`
- activity camp hunt `bot_ai.cpp:6426`
- blue spell hunt `bot_ai.cpp:7186` (this one used to call `profiledMobs` and walk every definition again, so it was a second `mob` span)
- activity camp spot `bot_ai.cpp:7416`
- farm-name hunt `bot_ai.cpp:7505`
- pull pick, nearest pull, and the "why no target" count `bot_pull.cpp:728`, `bot_pull.cpp:790`, `bot_pull.cpp:1496`. The link check reads `zoneLiveList` instead of every definition.

`farmIndex` and `crowdSnap` stay on the full list: dead mobs stay at `m_SpawnPoint`, and the crowd snapshot records all of them. Camp-name matching for a "pull bats" order stays on the full list so an unspawned family still counts.

### Real players — `bot_world.cpp:750`

`leaveForPlayers` walked the zone's real-player index (TK4) and then each player's distance. An empty zone still did the lookup. Hunts called it before the distance test, so a far dead definition paid for it.

Fix: an empty index returns immediately, and the leeway setting is the per-tick `playerLeeway()`. Hunts and pulls test distance before `leaveForPlayers`. With `QUIET_ZONES` on, most zones have no real players, so this is a small slice of the hunt time above, not the 8 ms.

### Aggro scan — `bot_ai.cpp:989`

`combatTarget` already read the hot list. It called `seaOn()` and `distance()` per hot mob, and `isDead()` before the range test.

Fix: the threat radius is squared once, `seaOn()` is once per scan, and a mob outside the radius skips `isDead()`. Same nearest-target choice. This is a small part of `combat`, not of `checks`.

`PathFind::Clear` on the idle stand is unchanged. `Clear` resets path flags, not only the waypoint vector, and an empty clear is not the 8 ms.

## Self-review

Reviewed the uncommitted diff with Bugbot twice (once before the blue-hunt and pull live-list edits, once after). Each pass reported two findings, and the validator dropped both:

- The engaged set and `huntTarget` test `animation == Attack` instead of `PAI->IsEngaged()`.
- That would miss a mob that stays engaged while casting.

`CAIContainer::IsEngaged()` is `return PEntity->animation == xi::Animation::Attack` (`src/map/ai/ai_container.cpp`). The hot list still includes a mob whose battle target is set, which is what `combatTarget` uses when animation leaves Attack for a weaponskill or spell. The old engaged set used `IsEngaged()`, so the new set matches it. No change for those findings.

Checked while reading the diff:

- `Span::finish` is idempotent. The early `checks` span stops before combat; its destructor does not add the rest of `think`.
- The setting-tick guard is destroyed after the minute log, so the log still sees this tick's cached switches.
- `absorbZoneMob` returns before `isAlive()` when `PAI` is null, so a mob with HP and no AI does not dynamic-cast through a null pointer. The old `isAlive()` would have. Such a mob can still be on the hot list if it is marked.
- `openZoneFill` takes pointers into the per-zone maps. `unordered_map` rehash does not invalidate references to elements, and nothing clears those vectors during the walk.
- Pull and hunt picks that moved to the live list already rejected `!isAlive()`. A spawn after the walk waits one tick.

Compiled this worktree with `grok-job build` (what `build_worktree` runs) after the last edit: `BUILD OK (lsb-bots-job-tk7): 26 bot objects compiled`. The same command through `build_worktree` on the final tree linked `xi_map` with no compiler errors. An earlier compile of the tick-cache and zone-fill changes also returned `BUILD OK` before the blue-hunt and pull edits.

## Review fixes

- `bots.h` generation: `endSettingTick` zeroed the counter and the next `beginSettingTick` always published 1, so a hot reload never missed. A separate counter now only increases, and each tick gets a new generation.
- `bots.h` `settingOr`: a missing key kept the first caller's default for every later caller. Missing keys are not memoized, and every `bots.SHOPPING` read defaults to `false`, matching `shoppingOn` and `settings/bots.lua.example`.
- `bot_pull.cpp` link crowd: `isAlive()` ran before `PAI != nullptr` on a live-list mob, and `isDead()` dereferences `PAI`. The AI pointer is tested first.
- `bot_ai.cpp`: deleted `noteMobTarget` and `noteZoneMob` and their declarations. The zone walk only uses `absorbZoneMob`.

## Self-review (fix round)

Reviewed the uncommitted diff with Bugbot after these four fixes. Bugbot found no bugs. No code change came out of that pass. A comment on the generation counter was clarified afterward so it does not read as if a reload were ignored. Compiled this worktree with `grok-job build` (what `build_worktree` runs) after that comment: `BUILD OK (lsb-bots-job-tk7): 26 bot objects compiled`.
