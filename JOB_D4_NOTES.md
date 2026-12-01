# Job D4 notes

Zero-behaviour dedupe in `bot_mission.cpp`, `bot_hourglass.cpp`, and `bot_bags.cpp`, plus declarations in `bots.h`. No settings, no server sources, no commit.

## Findings

### Done: NPC errand helpers (MI D1, EC §2)

One copy lives in `bots::errand` (declared in `bots.h`, defined at the bottom of `bot_mission.cpp`). The three files import the identical ones with `using` and keep a one-line wrapper where the copies were not the same function.

Shared as-is: `eventArea`, `fighting`, `standUp`, `realPlayerNear` (6 yalms), `sendTalk`, `endCutscene`, `gilOf`, and the constants `kCancelOption`, `kStand`, `kPlayerGap`, `kEventWait`, `kPlayerWait`. `endCutscene`'s mode defaults to 0, which is `GP_CLI_COMMAND_EVENTEND_MODE::End`. Mission still passes `UpdatePending` (1) at the three update sites.

### Done: `approachCircle` / `approachMap` (MI D6)

`approachCircle` travels with `goTo` when `parent == 0` and the bot is not already in the battlefield. Every other case builds a `MapDoor` from the circle and calls `approachMap`.

### Done: `walkNm` / `walkSlay` (MI D8, that pair only)

Both call `walkHunt`. The mob lookup, the yield wording, whether engaging clears `farmNoted`, and the "waiting on copper quadav" line stay parameters.

### Done: gausebit ask block (MI D4)

`askGrass` owns the two party lines, the "asks the party" log, and the two stop logs. Each call site still chooses its own hour: `grassAskAt` or `noteGrassHour` or neither. `holdGrass` is that helper for the flies-too-high / no-source case and still always notes the hour.

### Done: battlefield circle coordinates (MI D5)

`maatCircle` and `beyondCircle` copy entrance, parent line, and exits from `circleInZone`. Chamber of Oracles (zone 168) is not in `kCircles`, so that geometry stays written out. `mapFor` builds the Qu'Bia (206) and Throne Room (165) doors from those same circle rows. `bcnmId`, `menu`, `minPlayers`, and the registrant rules are still set by the caller and are not copied.

### Done: nation chain prefixes (MI D9)

`kSandy`, `kBastok`, `kWindy`, and the three `*Abroad` arrays were prefixes of the rank-6 arrays (checked row for row). `chainFor` now returns the rank-6 array with a cut length: rank 1 is 12 / 10 / 19, abroad is 54 / 39 / 54. `static_assert` checks the fact at each cut (`SandyFinish13`, `SandyHalver507`, and the Bastok and Windurst matches). The rank-6 switch is still tested first, then abroad, then rank 1.

## Skipped

Not in this job's item list, or the other copy is in a file this job cannot edit:

- `realWithin` (MI D13). Same walk as `realPlayerNear` with a caller-chosen gap. Left as its own function.
- `stopWalking` and `inventoryCount` (EC §2). Not in the helper list for this job.
- `eventZone` in `bot_keyalliance.cpp`, `standUp` in `bot_trade.cpp` (a different variant), and `gilOf` in shop, route, and auction. Route's copy also checks `ITEM_CURRENCY`. Those files were not in scope.
- MI D2, D3, D7, D10–D14, and the rest of D8 (the subjob spot cache and `lotSubjobItem`). Other files, or not named in the job.

## Lines

`git diff --numstat` against this worktree:

| file | added | removed |
|---|---:|---:|
| `bot_bags.cpp` | 13 | 112 |
| `bot_hourglass.cpp` | 14 | 120 |
| `bot_mission.cpp` | 346 | 455 |
| `bots.h` | 27 | 0 |
| **total** | **400** | **687** |

Net 287 lines removed.

## Differences kept as parameters

- `resolveNpc(matchStoredId)`. Hourglass and bags: a look in this zone hits, and success is `npcId != 0`. Mission: the hit also requires the stored id to equal the npc argument, and success is `targid != 0`.
- `dropSide(reason, missionStyle)`. Reason strings stay `"mission"`, `"hourglass"`, and `"bag"`. Only the mission call returns immediately on a bazaar or auction, then ends a wounds farm or sets `activity` to `None`.
- `walkHunt(findMob, limitBreakLabel, clearNoted, waitingOn)`. See the bug notes below.
- `askGrass(party, noteHour, stopSolo, negativeAsCrane)`. The hour clock stays at the call site.

## Looked like a bug, left unchanged

- Mission `resolveNpc` compares the stored runtime entity id with the static npc id it was asked for. That cache hit is stricter than the hourglass and bag copies. Kept via `matchStoredId`.
- `walkSlay` never says "limit break" in the yield line. `walkNm` does, when the trip is a limit break. `walkSlay` also clears `farmNoted` once the quadav is engaged, and logs `mission waiting on copper quadav` while it is missing. `walkNm` does neither.
- The cohort-party grass stop treats `flies < 0` as the crane-fly ask, not as "no source". The licence ask and `holdGrass` still log "no source" for that count.
- The licence ask (`withRealPlayer`) arms `grassAskAt` for an hour before it speaks, including when the only line is a stop log, and it does not call `noteGrassHour`.
- `holdGrass`'s old `else` logs "no source" for every non-zero count, not only `flies < 0`. Every caller passes `<= 0`. The merged function still does that.

## Self-review

A first pass of `holdGrass` through `askGrass` would have said the crane-fly line for a positive fly count. The old `else` logs "no source" for any non-zero count. Callers only pass `<= 0`. The non-zero path was put back before the compile, so the function matches the old body.

Bugbot on the uncommitted diff: no bugs.

bot-reviewer on the uncommitted diff: no issues. It checked the cutscene mode, the two NPC cache tests, the mission-only bazaar bail, the chain prefixes, the circle geometry, `approachCircle`'s parent-0 `goTo`, the two hunt walkers, and the gausebit lines and hours.

Build: `build_worktree` on this worktree compiled `bot_bags.cpp`, `bot_hourglass.cpp`, and `bot_mission.cpp` and linked `xi_map`. The log `/home/cocien/src/grok-logs/build-lsb-bots-job-d4.log` has those three objects and `Linking CXX executable src/map/RelWithDebInfo/xi_map`, and no `error:` line. The client call timed out while the build waited on the shared lock; the build itself finished after that.
