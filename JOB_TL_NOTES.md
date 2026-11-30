# Job TL — idle bots live in cities

`TOWN_LIFE` defaults to false. Nothing in the idle stand, the old NPC stroll, party follow, or the Jeuno bazaar trip changes until it is turned on.

## Idle cases

The mood is one small hook in each place a free bot used to stand or stroll. `townDropIfBusy` runs at the top of `think`, before any early return, so a shop, a hunt, or a fight does not leave `/away` or a bazaar up.

| Where | File:line | What it does |
| --- | --- | --- |
| Start of `think` | `bot_ai.cpp:13479` | `townDropIfBusy`. Not free, or the switch just went off: drop the mood. |
| Empty-zone stand | `bot_ai.cpp:14856` inside `standIdle`, called at `14894` and `15391` | `townAdvance`. The clock moves. No path. The stand still clears the path afterwards. |
| Party follow | `bot_ai.cpp:15942` | `townAct` before follow. A cohort party idling in its home city takes a mood. A real player's party, a camp walk, and an event meet follow as before. |
| Following a real player | `bot_ai.cpp:15918` | `townRelease`, then the existing walk to that player. |
| Home city, no party | `bot_ai.cpp:16013` | `townAct`, then the same return that used to stand there. Not home yet: the existing walk home, and no mood. |
| Cohort leader, party not ready | `bot_ai.cpp:16225` | `townAct`, so a leader whose members are on moods does not freeze. (The old hook before hunt / seek prey was removed in the review fixes.) |
| `wander` town branch | `bot_ai.cpp:2074` and `2081` | `townAct` owns the walk, including one already on the path. The field roam is unchanged. Seeking in town still calls `wander`, so it uses the same moods. |

A bot in a party only gets a mood when it is a cohort member, already in that cohort's city, not with a real player, and not heading out. `townFree` rejects citizens, errands, shops, crafts, a set `returnUntil`, a route, a recruit, combat, and any activity other than none or seeking.

## Moods and odds

Read each pick from settings, so a reload is seen. No cache. If the three shares sum to 0, the defaults below are used. The roll is over the sum.

| Mood | Default share | What it does |
| --- | --- | --- |
| Walk | `TOWN_WALK_PCT` 55 | A landmark, then a pause of 30 seconds to 5 minutes. About 35% of pauses `/sit`. Walking speed (`PathAround` with no `PATHFLAG_RUN`). |
| AFK | `TOWN_AFK_PCT` 25 | Stand or `/sit` (about half) until the mood ends. Ignores say, shout, yell, tell, and linkshell. Party lines still become orders (`bot_chat.cpp:1689`). About 40% send the same config packet as `/away`. |
| Bazaar | `TOWN_BAZAAR_PCT` 20 | Only if `townHasSellable` finds something the existing pricer would list. Otherwise the walk/AFK shares are used. A full row does the same. |

Each mood lasts 15 to 60 minutes. The next point is chosen when the walk ends, not every tick. One `navClosest` snap, then one `PathAround` when the path budget allows. A snap the budget defers retries the same point. A point the mesh cannot reach (nothing, or farther than 8 yalms) is skipped. Standing on the spot already counts as arrived. Walk and AFK points hold at most 3 bots. A bazaar tile holds `TOWN_BAZAAR_MAX` (default 1, and 0 is treated as 1).

An empty zone does not path. `noteTownWatch` (`bot_module.cpp:1539`) stores the zones `occupiedZones` already computed for the tick. With nobody watching, the clock still advances and a path that was started is cleared. The minute line (`bot_module.cpp:1296`) prints `bots: town life: <zone> walk N, afk N, bazaar N` only when some mood is live. Each pick logs once: `bots: <name> town walk|afk|bazaar in <zone> for N min`.

A real player within 2 yalms of an NPC this bot is standing on (and within about 6 of the bot) steps the bot about 3 yalms off that NPC, at most once per 20 seconds. The check uses `realPlayerIds`, not a scan of every character, and it waits 20 seconds when the spot is clear too.

Logout (`bot_module.cpp:4697`) and a map handoff (`bot_module.cpp:4190`) call `townRelease`, so the sit, the prices, and `/away` do not survive the character being torn down.

## Bazaar

The town sit reuses `fillQuotes`, `listsItem`, and the comment / menu / price / publish / sit packets. It does not set `Activity::Bazaar` and does not set `bazaarOffer`, so it does not start the Jeuno trip. `BazaarTrip::fixed` skips the Jeuno row picker and the "yield the tile" walk. `townBazaarBegin` sets the spot to where the bot is already standing, so phase 0 does not `walkTo` (that path runs). The mood ends the sit. The 120 minute bazaar timer is only a backstop inside the packet sequence. `stopActivity` leaves a town sit in place. A bag purge keeps stacks the town sit would list, including before a price is written.

Lower Jeuno and Port Jeuno use the existing row tiles. Bastok Markets, Southern San d'Oria, and Windurst Woods get four tiles, 8.5 yalms in front of the auction counter and 3 yalms apart.

## City table

`bot_town_data.h`, 229 points, same shape as the camp table. Zones: Southern, Northern, and Port San d'Oria, Chateau d'Oraguille, Bastok Mines, Markets, Port, and Metalworks, Windurst Waters, Walls, Port, Woods, and Heavens Tower, Ru'Lude Gardens, Upper, Lower, and Port Jeuno, Rabao, Selbina, Mhaura, Kazham, Norg, Tavnazian Safehold.

Coordinates come from `data/zones/<zone>/npcs.yaml` and the zone lines in `zone.yaml`. Each spot is a few yalms off the NPC on the side they face. Gates are 8 yalms inside the city, toward the landmarks, and only where the destination zone is a city or a field. Mog-house doors are same-zone lines, offset back into the city so the bot does not zone. Warp markers and dungeon lines were left out. Heavens Tower's extra people (Kupipi, Zubaba, Foo Beibo) use that same offset after the warp markers were dropped.

The navmesh files are not on disk (`navmeshes/` under the server trees is empty), so `findClosestValidPoint` was not run offline. At runtime `navClosest` snaps each point, and a walk drops one the mesh cannot reach.

## Event nights

Job ES is not in this tree. `eventGathering` and `eventAttends` are weak no-ops in `bot_town_hold.cpp` (a separate file, so this tree's calls are not baked in). While a cohort is gathering and that bot attends, `townAct` drops the walk and returns false, and the existing follow or stand runs. ES's strong definitions replace the weak ones when that file is linked. LTO is on in the test build. The weak functions are `noinline`, and the calls sit in another translation unit. If a link ever inlines the weak body and ignores ES's definitions, cohort members could still stroll on an event night. Worth a look when ES is merged.

## Settings

Added to `settings/bots.lua.example` and `BOTS_GUIDE.md`. `settings/bots.lua` was not touched.

| Switch | Default |
| --- | --- |
| `TOWN_LIFE` | false |
| `TOWN_WALK_PCT` | 55 |
| `TOWN_AFK_PCT` | 25 |
| `TOWN_BAZAAR_PCT` | 20 |
| `TOWN_BAZAAR_MAX` | 1 |

The build overlay does not copy `settings/bots.lua.example` (the server tree keeps its own). The guide and the C++ are what the compile sees. The example in this worktree is the one to merge.

## Test

Turn `TOWN_LIFE` on. A player in Lower Jeuno should see bots walking between the auction house and the home point crystal, some sitting still, and a few bazaars on the row by the auction house. An empty city should not path. With the switch left false, the idle stand and the old stroll should look as they do today.

## Self-review

`build_worktree` on this worktree: `BUILD OK (lsb-bots-job-tl): 28 bot objects compiled`. The log compiled `bot_town.cpp` and `bot_town_hold.cpp` and linked `xi_map` with no `error:` lines. That run is the tree after the review fixes below.

Bugbot on the uncommitted diff: a mood could stay up because shop, hunt, and combat return before `townAct`. Fixed with `townDropIfBusy` at the start of `think`.

The project reviewer, four findings, all fixed:

- `clearMood` called `isDead()` with no `PAI` check. `isDead` reads `PAI`. A null AI now skips the packets and keeps the bazaar and `/away` flags so a later tick can clear them.
- Dying cleared `townBazaar` without `bazaarShut`, so the prices stayed up and the recovery thought there was nothing to close. A tick that can send packets shuts the bazaar before it drops the flags.
- `/away` during a cutscene was forgotten when the mood was erased, because the config packet does not send in an event. The same is true of `bazaarShut`. The mood entry stays until `isAway()` is false and the bazaar has actually closed.
- Every standing bot scanned the whole zone every tick to see if it was blocking an NPC. The scan now uses `realPlayerIds`, checks `PAI` before `isDead`, and waits 20 seconds even when the spot is clear.

Also fixed while reading the same paths: a public `followStep` declaration collided with the file-local one and the call outside that block was ambiguous. The body stayed file-local (`stepCurrentPath`); `followStep` is a wrapper. `PathAround` failing used to retry the same goal forever. A refusal skips the point. A spent path budget retries it. `stopActivity` no longer wipes a town sit's trip or spot.

Not done here: launching the client, editing the server trees, committing, or changing `settings/bots.lua`.

## Review fixes

Each finding in `REVIEW_FINDINGS.md`, checked against the code. Line numbers are after the fixes.

1. **A solo bot in a city never leaves (bot_ai.cpp, before hunt).** Real. The hook ran before `huntTarget`, `seekPrey`, and the gather, fish, and craft rolls, and nothing in `townFree` let go. Removed that hook. A solo bot now gets a mood only in `wander`'s town branch (`bot_ai.cpp:2081`), which runs after hunt, seek, and those rolls found nothing. That is the same place the old town stroll ran. `townFree` also rejects a set `preySpot` (`bot_town.cpp:206`), so a camp seek through the city drops the mood on the next tick. With ACTIVITIES on, the picker still runs first (`activityOwns`), and only a Seeking activity in town reaches `wander`.
2. **Cohort members stop following a leader who leaves.** Real. `townFree` now lets a party member take a mood only while its party leader is a pool bot in the same zone, is not on a route, and has a live mood of its own (`bot_town.cpp:219-231`). A leader heading out sets `headingOut` or `returnUntil`, so its own mood drops. The member's `townDropIfBusy` then drops the member's mood, and `followOrDynamis` runs again. A leader whose members are spread out on moods fails `partyReady`, and used to fall out of the whole branch and stand still. A last `else if` gives a bot leader that is not with a real player its own mood (`bot_ai.cpp:16225`). Outside a cohort city, and with TOWN_LIFE off, it does nothing.
3. **A sitting bazaar bot blocking an NPC never steps aside.** Real. `yieldSpot` now stands up and starts the step-aside walk on the same tick (`bot_town.cpp:647`). If the path budget or the mesh snap has to wait, `yieldUntil` is set to the current tick, so the next tick tries again before `onBazaarSit` can sit. `asideFrom` now reports a deferred snap separately (`bot_town.cpp:527`).
4. **A town bazaar mood throws away a real BAZAAR trip.** Real. New `townBazaarYield` (`bot_town.cpp:870`) closes the town sit and its mood. It returns false while the prices are still coming down. All three starts of a real sit call it first and wait a tick while it is still closing: the `bazaarPreferSell` branch (`bot_ai.cpp:16118`), the activity picker (`bot_ai.cpp:7771`), and the EG farm sit (`bot_eg.cpp:1000`). `startBazaar` and `beginFarmSit` also refuse while `townBazaar` is set (`bot_shop.cpp:3236`, `3281`), so `bot.bazaar` is never shared.
5. **A mood re-pick orphans a priced bazaar.** Real. `pickMood` now returns false when `endBazaar` did not finish, or when `/away` is still on (`bot_town.cpp:358`). The state is left with no mood, so the next tick tries again. `ensureMood` passes that up (`bot_town.cpp:602`). `townAct` then returns true and only stands, and `townAdvance` returns.
6. **A held `gTown` entry stays live and outlives logout.** Real. In the hold case, `clearMood` now sets `mood = None`, `point = -1`, and clears the walk flags, keeping only `away` and `bazaarOpen` for the retry (`bot_town.cpp:317`). It is then out of `townAfk`, occupancy, and the minute line. Logout and handoff call the new `townForget` after `townRelease` (`bot_module.cpp:4701`, `4192`), so the entry is erased even when it is held.
7. **`/away` saved with the character survives a crash or a held logout.** Real. `townDropIfBusy` runs at the top of every `think`, whatever TOWN_LIFE says. It now sends the same config packet to turn `/away` off for a pool bot that is `/away` with no town state (`bot_town.cpp:882`). It skips a bot in an event, zoning, not Normal, or with no AI. Nothing else in the module sets `/away` (grep `AwayFlg`/`isAway`), so this clears only a flag left over from town life. It runs at the first think after login and any time later.
8. **The event-night hold is a stub.** Real, and it stays unmet until job ES is merged. Job ES is not in this tree, so `eventGathering` and `eventAttends` are still the weak `false` stubs in `bot_town_hold.cpp`. On an event night, cohort members idling in their home city can still take moods. Once ES lands, its strong definitions (same signatures in namespace `bots`) replace them, or `townEventHold` should call ES's real API directly. Link order: module sources are added straight into `xi_map`'s `APP_SOURCES` (`src/map/CMakeLists.txt:181-182`, `xi_collect_modules`). They are object files, not a static archive, so a strong definition always beats the weak one at link time. Under LTO the linker's resolution still picks the strong one.
9. **An AFK bot with no free point freezes for the whole mood.** Real. `runMood` now holds an arrived bot only while `tick < pauseUntil`, for AFK too (`bot_town.cpp:818`). An AFK point sets `pauseUntil` to the mood's end, so a real AFK spot is unchanged. With no free point the pause is 30 seconds, and then `choosePoint` runs again.
10. **`stopActivity` keeps a Seeking spot while a town bazaar is armed.** Real. The keep now needs a town trip that has actually begun: `townBazaar && bazaar && bazaar->fixed && which != Activity::Bazaar` (`bot_ai.cpp:4420`). During the walk phase the stopped activity's spot and trip are reset as before.

Review fixes, self-review: two passes over `git diff`. One fix during the passes: `asideFrom` merged "budget deferred" with "no mesh point", so a deferred snap still waited 20 seconds. It now retries on the next tick, as in item 3. Not verified at runtime (no client, no live server): the leader-gated member moods, the stand-and-step timing, and the stale `/away` clear at login. Build: `grok-job build` on this worktree gave `BUILD OK (lsb-bots-job-tl): 28 bot objects compiled`.
