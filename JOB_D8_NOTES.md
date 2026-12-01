# Job D8 notes

Zero-behaviour dedupe of tick profiling and three repeated blocks in `bot_module.cpp`. Files touched: `bots.h` (tickprof only, plus `<iterator>` for the minute-line builder) and `bot_module.cpp`.

Diff against HEAD: **411 lines removed, 310 added** (`bots.h` 210 removed / 173 added, `bot_module.cpp` 201 removed / 137 added).

## Findings

### B1. `tickprof` fields and the 39-case `add()` switch — done

`Ms::v` and `Totals::v` are `std::array` indexed by `Part`. `add()` is one store. `Span::depth` is `held[kParts]` instead of a 48-slot array. `Part::Count` is not a bucket; it is one past the last part so the array size follows the enum.

`navqN` and `loginN` stay separate counts per tick (not milliseconds). `near` and `away` stay separate: they are not `Part`s and do not enter the cover. `pathbudget::Charge` still does `++totals().navqN`, so that line was not edited.

The minute line is built by `minuteClause()` from `kMinute` (print order, historical names, and the parenthetical tails). `static_assert(minuteCoversParts())` fails the build if a part is missing or listed twice. The `ShowInfoFmt` prefix and the `pilotNote` suffix are unchanged. The clause is the old profile text: ` idle {:.1f} … navq {:.1f} ms ({:.1f} queries) … activity {:.1f} (roll … errand {:.1f}) … checks {:.1f} (gate … late {:.1f}) … login {:.1f} ms ({:.1f} steps) near {:.1f} away {:.1f}`. Names that are not the lowercased enumerator stay `lsupkeep`, `pkt`, `gate`, `struck`, `stand`, `late`.

`covers()` is unchanged. A new part still defaults to taking the cover.

### D3. Tank / healer / support fold, four copies — done

`foldRole` is the one member fold (tank, first healer, else support, highest level). A red mage taken as the healer still does not also count as support, because `healer` is set before the support test.

- `rolesOf` walks `Bot*` and still skips a null entity, then calls `foldRole`.
- `lfmLine` and `formParties` call `rolesOfChar`.
- `askSeekers` calls `foldRole` inside its own level loop.

Not done, and left alone: exporting `healerRank` / `tankRank` from `bots.h`, and the copies in `bot_eg.cpp`, `bot_gear.cpp`, and `bot_combat.cpp`. Those files are outside this job, and `bots.h` was limited to tickprof.

### D5. Starter-walk teardown — done

`dropStarter` and `holdStarter` replace the repeated clears inside `tick()`. `holdStarter` is the three identical `StarterRetry{ now + moveHopMinutes(), job }` writes.

Not done: moving the whole starter block out of `tick()` into a member. That only relocates it. The maps are function-local statics; moving them would be the lifetime change in B11, which this job does not own.

The four `bot.toStarter &&` tests inside `if (bot.toStarter)` were removed. Nothing between the outer test and those branches clears the flag, so they were always true.

Two flag-only clears stayed as `bot.toStarter = false` and do not go through `dropStarter`: no `soloPlace` in the move-party branch, and no `soloPlace` (or the instant travel) in the `due` branch. Those paths never erased the maps.

### D6. `handoff()` recruit bookkeeping — done

`handoff` now calls `recruitKeep` and `applyRecruit` at the same point as the old inline walk (after `removeCharFromZone`, which is not Shutdown, so `PParty` is still there).

## Differences kept as parameters

- `rolesOfChar(PChar, seedHighest)`. `lfmLine` passes true, so an empty member list still reports the leader's level. `formParties` passes false, so an empty member list stays at highest 0. Jobs are still taken only from the members (or from the character alone when there is no party).
- `askSeekers` keeps its own `uint8` lo/hi. An empty party sets lo to 255 and hi to 0, and the healer want uses `max(lo, hi)`, which is not `Roles::highest`.
- `rolesOf` still skips a null entity. The party-member folds do not. A null member still crashes on `GetMJob`, as before.
- `applyRecruit(..., writeZero)`. Handoff passes true: a party id of 0 is still stored and `noteRecruitChanged()` still runs. Logout passes false: a 0 id is left untouched, which is what `applyRecruit` already did.
- `dropStarter({clearNear, clearRetry, route})`:
  - flag already down: clear near, keep the retry hold, end the route only when it is named `"starter"`. Setting the flag false again is a no-op.
  - does not qualify, or an errand with no starter spot: clear near and the retry, end a named route.
  - stalled in the goal zone: clear near, do not end the route, then `holdStarter` overwrites the retry.
  - standing on the spot, or `travel` moved: clear near and the retry, do not end the route.
  - `travel` did not move: clear near, end a named route, then `holdStarter`.
  - `routeToZone` failed: do not clear near (that branch already erased it on the zone line), always `endRoute`, then `holdStarter`.
- Goal erase is by character id. The old in-zone paths erased the `find` iterator. That iterator is this character's goal, so the element removed is the same one.

## Looked like a bug, left unchanged

- Handoff notes a recruit change even when `GetPartyID()` is 0 (the stored id does not change, but `noteRecruitChanged()` still runs). Logout does not. Kept via `writeZero`.
- `starterGoals`, `starterNear`, `starterRetry`, and `starterShipHold` are still function-local statics. They are not erased on logout or handoff (audit B11). Out of scope.

## Build

`build_worktree` was started on this worktree. The client call timed out while the link was still running. The job script's build then finished on its own: `bot_module.cpp` and the other bot objects compiled, the log has no `error:` lines, and `xi_map` was linked and copied (17:30:30). That is the script's BUILD OK path.

## Self-review

Checked each starter path against the old order (flag, goal, near, retry, route, then the hold), the role-fold seeding (`lfmLine` vs `formParties` vs `askSeekers` lo/hi), and the minute-line pieces against the old format string.

Bugbot on the uncommitted diff: no bugs. bot-reviewer: no issues. Nothing further was changed after that.
