# Job N1 notes (2026-11-25)

Wiring of Z1 to Z2, plus the one compile error that wiring removes. `settings/bots.lua.example` was checked and left unchanged: every `settings::get` key in the module is spelled the same way in the example (`ACTIVITIES`, `FISH_CHANCE`, `CRAFT_CHANCE`, `SOLO_BELOW`, `JOB_CHANGE`, `GATHERING`, `GATHER_CHANCE`, and the rest).

The map was not compiled. This PC has no build of the server.

## Wiring

### Fish and craft are activities

Z1's four stubs in `bot_ai.cpp` (`startFishing`, `onFishing`, `startCrafting`, `onCrafting`, each returning false) are gone. They sat between `runSeeking` and `startSolo`. `startSolo` now begins at `bot_ai.cpp:3586`. The picker calls Z2's functions.

- `bot_ai.cpp:3717` Fish. `startFishing` must succeed and leave `bot.fishing` set. `tripReason` is cleared, `activitySpot` is the water (`fishing->zone`, `fishing->spot`), then `beginActivity` for Fish with reason `fishing` and the 30 minute activity window.
- `bot_ai.cpp:3726` Craft. Same shape. `activitySpot` is `crafting->zone` and `crafting->spot` once the bot is placed, otherwise `crafting->anchor`.
- `bot_ai.cpp:3741` `runActivity` takes `botIds` and passes it to `onFishingTrip` / `onCraftingTrip`. `bot_ai.cpp:5189` is the only caller and now passes `botIds`.
- `bot_ai.cpp:3754` and `bot_ai.cpp:3760`. When the trip handler returns false and the activity is still Fish or Craft, `stopActivity` uses `tripReason`. An empty reason is logged as `done`.
- `bots.h:323` `Bot::tripReason`. `bot_trade.cpp:1282` and `bot_trade.cpp:1469` store the stop reason inside `stopFishing` / `stopCrafting`, after the existing `stops fishing` / `stops crafting` line. Those functions do not call `stopActivity`. Callers that already name the activity (`party invite`, `joined a party`) keep that wording.
- Census. `noteCensus` already indexes the activity enum, so Fish and Craft are counted once `beginActivity` sets them. No census change.

`beginActivity` logs the zone from `activitySpot` when it is set, so the takes-up line names the water or the guild. Z2 still logs `goes fishing` / `goes crafting` from inside `startFishing` / `startCrafting`.

### One owner per trip

- `bot_trade.cpp:1302` `startFishing` rolls `FISH_CHANCE` only when `bots.ACTIVITIES` is false.
- `bot_trade.cpp:1480` `startCrafting` rolls `CRAFT_CHANCE` only when `bots.ACTIVITIES` is false.
- `bot_ai.cpp:5226` the hunt-look block still tries `startGather` on `GATHER_CHANCE`. The `startFishing` and `startCrafting` calls in that block run only when `activitiesOn()` is false, so they keep Z2's roll and Z2's order.

With `ACTIVITIES` on, the picker is the only start. A chance of 0 still means the hunt-look roll never starts a trip while `ACTIVITIES` is off (`GetRandomNumber(100) >= 0`).

### One item field

`Bot::needItem` is gone. `bots.h:330` `wantedItem` is the field Z1 farms and the field a failed craft fills.

- `bot_trade.cpp:1128` `rememberGap` writes `wantedItem`.
- `bot_trade.cpp:1545` a craft that actually starts clears `wantedItem` (the materials are in the bag).
- `bot_ai.cpp:3627` `startFarm` already farms `wantedItem` when it is set, and `adjustedWeights` (`bot_ai.cpp:3157`) already raises Farm for it. A failed craft therefore becomes a farm on a later pick. Z1 does not clear `wantedItem` itself.

### Job change before a pick, and not during a trip

`bot_module.cpp:816` calls `reviewJob` and `bot_module.cpp:850` calls `think` on the same tick. That order was already "roll, then pick." No change in `bot_module.cpp`.

A craft or a fish trip is standing in town, so the town-stop roll could have landed in the middle of it. `bot_gear.cpp:780` `canChangeJob` now returns false while `bot.fishing`, `bot.crafting`, or `bot.activity != Activity::None` (gather was already refused). `jobRolledTown` stays false, so the roll happens on the first idle tick, which is before the next pick. The same guard applies to `takeJob` and `partyJob`, because both call `canChangeJob`: a party-need job change waits until the trip is over.

### A new level-1 job is not sent to a camp

`campFitsSolo` (`bot_ai.cpp:2343`) already rejects a row whose `lo` is above the bot's level. The lowest row in `kCamps` is 6, so a level-1 job never matches a camp.

Levels 6 through 9 are under the default `SOLO_BELOW` of 10 and still matched the 6-15 rows. JC's rule for a new job under `SOLO_BELOW` is a starting area. `bot_ai.cpp:3592` `startSolo` reads `SOLO_BELOW`. While it is non-zero and the level is below it, `pickSoloCamp` is skipped and the existing starting-area path runs (`bot_ai.cpp:3609`). `SOLO_BELOW` 0 keeps the old order: try a camp, and only a level under 10 with no camp falls through to a starting area.

`runSolo` (`bot_ai.cpp:3290`) leaves a starting-area solo (`activityCamp == 0xFFFF`) in that area for the rest of the activity. The dry-camp repick at `bot_ai.cpp:3370` only runs for a bot already on a table camp. Seeking's camp-entrance walk (`bot_ai.cpp:3698`) is unchanged. `campFitsSolo` still refuses level 1 there; a level 6-9 bot can walk to a camp entrance to wait, and that path does not hunt.

Stops that used to clear only the trip, or only the activity, now clear both so the census cannot stay on Fish or Craft after the line is released:

- `bot_ai.cpp:4385` death stops fishing and crafting with `died` before `stopActivity`.
- `bot_ai.cpp:4888` the idle stand stops a Fish or Craft activity with `idle` after the trip stop. Solo, farm, gather, and seeking are unchanged. A free bot `activityOwns` still never enters this branch, so an empty zone does not cancel an activity.
- `bot_ai.cpp:5015` being attacked stops a Fish activity with `attacked`. Crafting is left running, as Z2 wrote it.

`bot_ai.cpp:2262` the weight comment now says fish and craft start Z2's trips, and that the chance rolls belong to the hunt look while `ACTIVITIES` is off.

## Build review

### Fixed

The stubs were a real compile error as well as the wiring gap. `bots.h:474` declares `startFishing` and `startCrafting`. The same signatures lived in `bot_ai.cpp`'s anonymous namespace. That namespace is an implicit using-directive of `namespace bots`, so `think()` (outside the anonymous namespace) had two candidates and the call was ambiguous. `const` on the by-value `tick` parameter is not part of the type, so the signatures did match. Inside the anonymous namespace, `startChosen` bound to the stubs and never reached `bot_trade.cpp`. Removing the stubs leaves one function each. `bot_ai.cpp:3718` and `bot_ai.cpp:5228` now resolve to `bots::startFishing` / `bots::startCrafting`.

### Checked, no source change

- Declarations in `bots.h` and their definitions. Public functions used across files (`travel`, `walkTo`, `zoneLocal`, `afterEra`, `reviewJob`, `takeJob`, `partyJob`, the fish and craft entry points) have one definition and matching signatures. Z2 and W both touched `bots.h`; the merged declarations match the `.cpp` definitions that remain.
- Anonymous copies. `neighborZones` is anonymous in `bot_ai.cpp` and again in `bot_trade.cpp` (the comment near `bot_trade.cpp:128`). `nameHash` and `freeSlots` are anonymous per file, and the two `nameHash` functions do not share a signature. `zoneLocal` has an anonymous two-argument form in `bot_ai.cpp` and a one-argument `bots::zoneLocal` in `bot_pool.cpp`. Different functions, no ODR collision.
- Includes for the server types these files use: `DropList_t` / `dropList`, fishing packets, the synth combine and craft-state types, `petutils`, `blueutils`, `puppetutils`, `charutils`. `jobpointutils::RefreshGiftMods` is declared in `job_points.h`, which `bot_gear.cpp` includes.
- Language. `..\freetail-server\cmake` sets `CMAKE_CXX_STANDARD` 23. Nothing added here needs a newer dialect. `tripReason.assign(reason)` takes `std::string_view`, which the C++17 library already provides.
- `db::preparedStmt` is only called with string-literal queries (`detail::CheckedQuery` from a consteval `Query`). A placeholder-count check over every `preparedStmt` in `bot_*.cpp` found no count mismatch. `db::selected` sites (`bot_ai.cpp` craft rows, `bot_pool.cpp` around lines 71, 152, and 251) are literals as well.
- `bot_trade.cpp` is part of the module because `Modules.cmake` globs `*.cpp` at configure time. That is already how Z2 landed it. No source change.

## Not settled without a compiler

- The map was not built, so link errors and missing generated headers are unproven.
- `Animation::Sitchair0` and `Animation::NewFishingStart` are used the same way as the server's own fishing code. The enum is generated from `data/enums/animation.yaml` (`sitchair_0`). The generated header was not opened.
- `bot_trade.cpp` still needs a CMake reconfigure before the glob picks it up, if this tree has never been configured since the file appeared. That is a configure step, not a source error.
