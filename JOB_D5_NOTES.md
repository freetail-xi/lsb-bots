# Job D5 notes

Zero behaviour change. Same support pick, same starting job, same log lines, packets, and queries.

## Findings

### Done: support-job pick (MI D2, CB finding 1)

`supportRow`, `supportOptions`, `raceFavors`, `nameHash`, and `pickSupport` in `bot_goals.cpp` matched the copies in `bot_gear.cpp`. The goals copies are gone. The table (`SupportOptions`, `supportRow`, `supportOptions`, `raceFavors`) stays file-local in `bot_gear.cpp`. `nameHash` and `pickSupport` are the one shared copy, declared in `bots.h` and defined in `bot_gear.cpp`, so `ensurePlan` and `loadCard` call the same functions.

The two bodies were the same. The only differences were comments: gear's note on `raceFavors`, and goals' note that the copy had to stay in step with `ensurePlan`. No parameter was needed. The goals call still passes `nameHash(bot, race, card.home)` into `pickSupport`, and a one-line comment there still says a NULL subjob uses that pick before the plan exists.

### Done: `startJobFor` (MI D2)

`startJobFor` in `bot_goals.cpp` matched `freshStartJob` in `bot_pool.cpp` (already declared in `bots.h`). Jobs 1–6 return themselves. The same card ids return WAR, MNK (Galka only), RDM, THF, or BLM. `loadCard` now calls `freshStartJob(card.home, race)` in the same place, with the same `startJob` 1–6 short-circuit. `freshStartJob`'s case comments were the only difference. No parameter.

### Skipped: BST jug logic (CB finding 3)

Inside these three files the jug test appears once, in `planGearFresh` (`bot_gear.cpp`). It rejects skill other than None or subskill under 21, then applies `shopSells` only when `bstSoloOn() && playerItemsOn()`. The other copies are `bestSold` and `heldJug` in `bot_bst.cpp`, which this job cannot edit. A helper used from one call site would not remove that duplication. Left as it is.

CB B1 said that filter used to run only when those two settings were on, so pet food could be planned as a jug. In this tree the subskill test already runs for every BST plan, and `shopSells` stays conditional. That looked like a bug in the audit. It is not changed here.

### Skipped: hand-built equip packets (CB finding 5)

One equip packet in these files, in `wearOwned` (`bot_gear.cpp`). `Category` is the bag the item was found in. `bot_trade.cpp`'s `sendEquip` always sends Inventory and does not check the slot afterwards, so calling it from `wearOwned` would change wardrobe equips. The other hand-built packets are in `bot_bst.cpp`, `bot_mission.cpp`, and `bot_trade.cpp`. Left as it is.

### Skipped: city and field zone bitmasks (CB finding 10)

One city test in these files, inside `inTownOrHome` (`bot_gear.cpp`): the City bit, or a mog house, otherwise `CanUseMisc(Mogmenu)`. No Outdoors|Dungeon test in `bot_gear.cpp`, `bot_goals.cpp`, or `bot_pool.cpp`. The other city tests are outside this job. Left as it is.

### Not merged: job abbreviation tables

`jobAbbr` in `bot_gear.cpp` and `bot_goals.cpp` both return `"??"` past the table. `bot_pool.cpp`'s `kJobAbbrev` uses `"?"` for the away diary line. Those are different strings, so they stay separate. Further copies live in `bot_eg.cpp`, `bot_pilot.cpp`, `bot_mission.cpp`, and `bot_module.cpp`.

## Lines

`git diff --numstat`: 11 added, 139 removed (net −128).

| file | added | removed |
|---|---:|---:|
| `bot_goals.cpp` | 2 | 139 |
| `bot_gear.cpp` | 6 | 0 |
| `bots.h` | 3 | 0 |

The gear functions were not rewritten. Six lines close the file-local namespace around `nameHash` and `pickSupport` and reopen it for the rest of the file.

## Differences kept as parameters

None. The merged copies agreed. Comments that only one side had stayed with the surviving copy, or as the one-line note at the goals call.

## Left unchanged

- Jug selection in `planGearFresh`, including the conditional `shopSells` check (see CB B1 above).
- The `wearOwned` equip packet, including a non-inventory `Category`.
- `inTownOrHome`'s city / mog-house / Mogmenu test.
- `jobAbbr` `"??"` versus the pool diary's `"?"`.

## Self-review

Bugbot on the uncommitted diff: no bugs.

bot-reviewer: no issues. The goals card still hashes the same name, race, and home, and still picks from the same table. `freshStartJob` matches the removed `startJobFor` on every job, including the Galka melee case. No log line, packet, or query changed.

Own pass: compared the two start-job switches case by case, and confirmed `nameHash` / `pickSupport` are the gear bodies with the same arguments at both call sites. `pickWeighted` still sees `raceFavors` and `kExtraWeights` after the namespace split (one unnamed namespace per translation unit). Nothing to fix, so no review rebuild.

`build_worktree` compiled `bot_goals.cpp` and `bot_gear.cpp` (`-Werror`) and linked `xi_map`. The log is `/home/cocien/src/grok-logs/build-lsb-bots-job-d5.log`: `[11/37]` goals, `[16/37]` gear, `[36/37]` link, and no `error:` line. The tool client timed out before it could return the `BUILD OK` text. `grok-job` prints that line only after `cmake --build` exits 0 with at least one bot object compiled, which is this log. A second `build_worktree` call was still waiting on the shared lock when these notes were finished; it builds the same tree.
