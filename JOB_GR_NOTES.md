# JOB_GR notes

`PLAYER_ITEMS` defaults to false (`bots.h:202`). Off, prepare and restock still create gear, ammo, gathering tools, ninja tools, and medicine. On, those `addItem` paths do not run. An idle bot, at most once every five minutes, tries a vendor, then a synth, then gathering or fishing, then a mob of its level, and otherwise keeps what it has.

## Item grants found

All of these are Lua `addItem` in `bot_gear.cpp`. Nothing else in this module calls `charutils::AddItem` or inserts an item row.

| What | Where | With `PLAYER_ITEMS` on |
| --- | --- | --- |
| Planned gear, including a stack of ammo | `bot_gear.cpp:1242` | Equip only if the bag already has it (`bot_gear.cpp:1227`). A piece with no player source is skipped and the plan takes the next one (`bot_gear.cpp:224`, `bot_ai.cpp:6591`). |
| Gathering tool (sickle, hatchet, pickaxe), 12 | `bot_gear.cpp:1321` | Remembered as `wantTool` and bought, crafted, gathered, or hunted (`bot_gear.cpp:1316`). |
| Ammo stack when the slot is empty | `bot_gear.cpp:1377` | Not created. If the bag already has it, it is equipped (`bot_gear.cpp:1368`). A vendor or a synth is tried first; otherwise the bow or gun is dropped for a throwing weapon, or the ranged slot is left empty (`bot_ai.cpp` `takeAmmo`). |
| Shuriken (`shihei`) | `bot_gear.cpp:1396` | Same want list. Off, this grant still runs. |
| Echo Drops, Silent Oil, Prism Powder | `bot_gear.cpp:1404` | Same want list. Off, this grant still runs. |

The auction miss is not an `addItem` itself. It sets `ahMissGear` / `ahAmmoMiss` so the lines above create the item.

- `bot_auction.cpp:1192` sets that miss after a trip. On, it does not.
- `bot_auction.cpp:1275` `auctionGrantLate` arms the same miss when the ten minutes run out. On, the timer is cleared and no miss is armed.

Rods, bait, crystals, and craft materials were not granted. Fishing and crafting already buy them when `SHOPPING` is on, and farm or gather them through the existing trips. Food is not granted anywhere in this module.

Two item creates were left as they are:

- `bot_linkshell.cpp:232`, `:236`, `:240` give the bot its own linkpearl, and `:260` gives one to a player who asked. A pearl is not sold, crafted, gathered, or dropped. Turning that off would drop the shells. Left for the owner.
- `bot_pool.cpp:151` inserts an empty `char_inventory` row when a character is created. It does not insert an item.

## What the want list does

`considerWants` (`bot_ai.cpp:6591`) runs from `think` only when the bot has no party, is not in a fight, and is not already on a trip. `nextWant` blocks another look for five minutes. It does not run while `activity` is anything but idle.

For each missing piece it uses the first source that works:

1. `shopSells` / `shopForSupplies` (`bot_shop.cpp:583`). The bot's gil, the shop budget, and the shop rank still apply. `SHOPPING` stays the gate for fishing and crafting. This call passes `playerWant` so a gear or ammo buy is not also waiting on `SHOPPING`. The buy packet and the log are the existing ones (`bot_shop.cpp:470`).
2. `playerCraft` (`bot_trade.cpp`). The craft skill has to reach the recipe. If the materials are in the bag, `pickSynth` makes that result (`bot_trade.cpp:1126`) through the existing synth packets. If they are not, and each missing stack can be bought, gathered, fished, or farmed, the bot goes after one of those instead of the finished piece.
3. `gatherSupply` starts the existing HELM walk (`startGathering`). A fish id starts the existing fishing trip.
4. `canFarmItem` / `startFarm` hunts a loaded normal mob in the same level window the farm already uses. No new path.
5. Otherwise `noteNoSource` (`bot_ai.cpp:6375`) logs `bots: <name> wants <item>, no player source yet (<reason>)` once per item per hour, and the plan skips that id. The bot keeps wearing what it has.

One idle check walks up to four tiers. Skipped ids stay out of the plan until a level-up (`bot_gear.cpp:1126`) or a job change (`bot_gear.cpp:1061`), and the list stops at 96. The auction bid still asks for the unskipped piece (`nextGearBuy`).

Ammo stops after the vendor and the synth (`no vendor or craft`). Up to four ammo tiers are tried. If none work, `bareRanged` drops bows and guns so the plan can pick a throwing weapon.

One trip starts per look. A closed vendor, a short rank, or not enough gil is "later", not "no source", and the bot goes back to hunting. Real players still come first inside the shop, gather, and hunt code that was already there. The auction house is not one of the four sources. With `AH_ENABLED` and `AH_BUY_*` on, bids still run, and a miss is not granted.

## Key off

`PLAYER_ITEMS` false: `playerPlan` does not apply skips, `shopForSupplies` ignores `playerWant` because nothing passes it, `pickSynth` does not look at `wantRecipe`, and `auctionGrantLate` / `buySome` arm the miss grants as before. Prepare and restock `addItem` lines are unchanged.

## Non-item grants (not changed)

- Exp catch-up: `bot_pool.cpp:1109` `charutils::AddExperiencePoints`, from `catchUp` (`bot_pool.cpp:1013`), while `CATCH_UP` is on.
- Skill cap: `bot_gear.cpp:1180` `capAllSkills` on every prepare.
- Corsair rolls: `bot_gear.cpp:1193` `addLearnedAbility`.
- Spells: `bot_gear.cpp:437` and `:460` `charutils::addSpell`.
- A new job stored at level 1, and the job bit unlocked: `bot_gear.cpp:873` `ensureLevel`, `bot_gear.cpp:880`.
- Level written at character creation: `bot_pool.cpp:45` through `:66` (`jobLevelQueries`), applied at `bot_pool.cpp:152`. Main level at `bot_pool.cpp:154`.
- Inventory grown to 80: `bot_gear.cpp:1185` `changeContainerSize`.
- No gil top-up. No direct key-item write and no direct rank write. Hourglass and mission rewards still change inside the event finishes, as those files already say. Rank points move when the bot trades crystals to the guard (`bot_mission.cpp:2129` `onRankPoints`).
- Zone request: `bot_ai.cpp:6140` `travel`. A local snap onto the leader: `bot_ai.cpp:678` and `:682` `WarpTo`. A snap back onto the navmesh: `bot_ai.cpp:592`. A death homepoint is the server's, not a new teleport.

## Not confirmed

- This tree cannot compile, and the client was not launched. The manager compiles.
- Whether a given ammo id is on a vendor in `bot_shops_data.h` was not checked item by item. The buy uses that table. If the best stack is not sold and the bot cannot synth it, a lower stack is tried, then the ranged weapon is dropped.
- A bot in a party does not run the want list, so it neither buys nor logs until it is alone and idle. The test needs `BOT_PARTIES` off, or a bot under `SOLO_BELOW`.
- The "no player source" line depends on the gear plan containing a piece that is not sold, not craftable at the bot's skill, not a HELM or fish yield, and not a drop from a mob in the farm window. A high-level plan does. A level 1 plan of only shop bronze may not.
- Linkpearls were left in place, as above.
