# Job PX notes

Compared with the server in `/home/cocien/src/server-grokbuild`. Nothing here was compiled; the manager builds it.

## 1. Charm

**Cause.** `charmChance` already follows `getCharmChance` in `scripts/globals/job_utils/beastmaster.lua` (base 50, minus `CHARMRES`, the BST-job level gap, `LIGHT_RES_RANK`, `CHARM_CHANCE`, then charmer CHR minus target CHR from `CBattleEntity::CHR()`, clamped 0–95). The roll is `chance > math.randomInt(1, 100)` in `attemptCharm`. There is no C++ `TryCharm`. Amphisbaena (worm), Myxomycete (funguar), Nival Raptor, and Phlebotomic Slug are `charmable: true` in `data/ecosystems.yaml`. Worm and funguar light rank −3, nival raptor −2, slug 0, which is why the logged percents sat in the 70s and 90s.

Those percents were printed for attempts the server never rolled. `ability_state.cpp` drops the job ability when the zone has `LosPlayerBlock` and `CanSeeTarget` fails (Gusgen Mines, Aydeewa Subterrane). A hidden worm never gets a name to charm. The bot still waited two seconds, saw no pet, and logged `charm failed (85%)`. A real miss at that percent is rare; nine failures in ten is that drop.

**Fix.** `bot_bst.cpp:113` still returns 0 when `Charmable` is 0, so a family the server will not charm is not picked. `charmSafe` skips a hidden mob. Line of sight is `charmSees` in `tryCharm`, and only once the mob is inside charm range, so a pillar does not reject the target before the walk. `tryCharm` stands or dismounts before that check. It does not send Charm, and does not store a percent, unless the animation is None or Attack and the AI can change state. The logged number is the chance computed at send time, with the charm staff already on.

**Log.** `bots: <name> charms <mob> (<pct>%)` and `bots: <name> charm failed on <mob> (<pct>%)` only after the server rolled. A wall or a buried worm produces neither line.

## 2. Fishing

**Cause.** `shopForFishing` bought bait only when the bot held none, so one worm started the trip. After the stack was equipped, it left the inventory bag. `gearSlot` looks only at the bag, so the next cast called `stopFishing(..., "no bait")` while bait was still in the ammo slot. That is the Miyo line. The same path is every fisher, not only a BST.

**Fix.** `bot_trade.cpp:833` `baitHeld` counts the bag and the ammo slot. `startFishing` and `beginGuideFish` buy before leaving unless a rod is held and bait is at least a stack of 12. `shopForFishing` tops a short stack up to 12 by buying the shortfall (12–25 when they have none) and still buys a rod when they have none. A preferred bait the level cannot use falls back to the cheapest. `beginCast` and the reel path leave for the vendor when fewer than 4 bait remain, or the rod is gone. The 15 minutes waits out that shop. `stops fishing: no bait` is only when the vendor cannot sell any.

**Log.** `bots: <name> goes shopping at <npc> in <zone>` instead of `bots: <name> stops fishing: no bait`. The stop line remains when there is nothing to buy.

## 3. Citizens

**Cause.** `visits` was logged only when the go-route arrived. A failed go set the phase to Back without arriving. Walking back into the home zone then took the other branch and logged `returns home`. Four returns and zero visits is that path: the trip ended before the city.

**Fix.** `bot_citizen.cpp:683` still logs the visit on arrival and sets `visitLogged`. `bot_citizen.cpp:688` logs `returns home` only when that flag is set. `bot_citizen.cpp:695` logs `turns back from <city> (<reason>)` when they get home without a visit. The reason is `no path` (`bot_citizen.cpp:744`) when the route fails after they have left, `travel off` (`bot_citizen.cpp:591`) when the switch is turned off while they are away, or `stuck in <zone>` (`bot_citizen.cpp:730`) when the walk home itself gives up. A trip that never leaves home is still silent.

**Log.** `bots: <name> (citizen) visits <city>`, `bots: <name> (citizen) turns back from <city> (<reason>)`, `bots: <name> (citizen) returns home`.

## 4. Rides

**Cause.** `considerRides` was reached whenever `MOVE_SHIPS` is on. A ferry whose wait plus voyage exceeded the hop cap (30 minutes; Selbina–Mhaura is up to about 19 minutes of wait plus about 16 minutes of voyage) was not offered. An over-cap ship route then called `giveUp`, and `giveUp` instant-teleports. The hop-cap clock also cancelled a bot already standing at the dock. A homepoint or survival guide into the goal zone is a few seconds and correctly beats the boat when the bot has that crystal. The boat lost even when the bot was in the port and the crystal was not held, which is when a player boards.

**Fix.** `considerRides` no longer drops a ride for being over the cap, and remembers a ship whose destination is the goal. `takeRide` boards that ship when the bot is in the port or one zone from it and the land chain has no homepoint, guide, or Warp anywhere on it, when no under-cap land route exists, or when the ship is faster. A chain that enters the goal by homepoint, guide, or Warp spell is kept instead. An over-cap route that already uses a ship or a dungeon exit is installed, instead of treated as no route. The hop cap does not run while the current hop is a ship or an exit, and landing clears the clock so the walk after the ship is timed on its own. A land route past the cap does not instant-hop. A walk counts one planned ride; a boarding counts once. A goal under the cap whose chain is empty is still no route, so the escape hop runs.

**Log.** `bots: <name> boards the <ship> toward <zone>` when they board. Once an hour, `bots: rides: <n> planned, <m> boarded`.

## Review fixes

- Hop cap after a ferry or exit (`bot_route.cpp` ride/exit landing): fixed. `walk.started` is cleared when that hop lands, so the walk after it has its own cap.
- Boat beats a homepoint (`takeRide`): fixed. Standing at the dock takes the ship only when the land chain has no Home, Guide, or Spell hop. A faster ship, or no under-cap walk, still boards.
- Charm line of sight at selection (`charmSafe`): fixed. The raycast is gone from `charmSafe`. `tryCharm` still checks line of sight once the mob is in charm range.
- Charm while sitting, resting, or mounted (`tryCharm`): fixed. The bot stands or dismounts first, the same sit packet fishing uses. A pose that is still not None or Attack drops the target. An ability already in flight still waits, because engaging would claim the mob.
- Empty under-cap chain returns Over (`resume`): fixed. `bestGoal` under the cap with an empty `chainOf` returns `PlanResult::None` again, so the escape hop runs.
- Restock ends the fishing trip (`restockTackle`, both call sites): fixed. The shop start is remembered, and `onFishingTrip` adds that wait onto `until`.
- Bait top-up buys a full stack (`shopForFishing`): fixed. A short stack buys 12 minus what is held. A preferred bait the level cannot use falls back to the cheapest.
- Rides planned overcounts (`installHops`): fixed. A Ride hop counts once per walk (`rideCounted`, cleared in `dropPaidPlan`). Replans do not count again.
- Per-tick raycasts in `pickCharm`: fixed. Distance, hidden name, and charm chance still run on the look. `CanSeeTarget` runs only in `tryCharm`, in charm range.
