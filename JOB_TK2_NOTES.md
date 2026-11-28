# JOB_TK2 notes

The sync9 soak at 579 bots was **263.3 ms** average, of which **upkeep was 172.9 ms** and **gear was 42.2 ms**. Upkeep grew with the online count (14 ms at 28, 89 at 440, 139–173 at 579), so it is per-bot work in the module tick. These numbers are estimates from reading the code at 579 bots. Nothing was compiled. The game client was not launched. `settings/bots.lua` was not touched. Nothing was committed.

The seven new buckets are pieces of the upkeep span. A wear pass is also still inside gear, because `wearOwned` keeps that span. Adding the new names to the other buckets counts that time again. They will not add up to the tick average. That is the same overlap the gear span inside upkeep already had.

## 1. Starter check — the large steady cost, about 50–150 ms while the flag is set

`bot.toStarter` is handled in `bot_module.cpp` (the block now at line 1154). While the flag stayed set, every tick called `soloPlace` (`bot_world.cpp` line 567). That copies the camp list (`findCamps` returns the cached vector by value, line 353) and `chooseSpot` calls `spotNear` (line 577), which tries up to eight navmesh positions.

The flag is not cleared while an errand is running, or while `moveSwapHeld` (`bot_ai.cpp` line 153) is holding a zone change for 60 seconds. A population that is shopping, fishing, or waiting out that hold pays the navmesh every 400 ms per bot. A hundred to two hundred bots at about half a millisecond to a millisecond each is most of the 172.9 ms, and it scales with how many are online.

The spot is still chosen once every 2 seconds, on a tick chosen from `charId` (`routineDue` in `bot_module.cpp`). Qualifying (level, zone, status) is checked every tick, and the flag drops on the tick it fails. An errand still does not call `soloPlace`. While it runs, `starterSpotExists` answers whether a camp exists, from a cache keyed by level and nation, and clears the flag on the tick that answer is no. The spot itself is chosen when the errand ends. A move-swap hold still looks, but every 2 seconds instead of every tick. The bot still leaves for the starter area. The wait is at most those 2 seconds, or the errand it was already on.

## 2. Wear — about 10–40 ms when many fights end together, inside upkeep and gear

`wearOwned` (`bot_gear.cpp` line 1571) walks every gear bag once per equipment slot, and for each item checks the other slots. One pass on a full set of bags is a few tenths of a millisecond to about a millisecond. It already ran only after a fight, a party change, or a prepare, not every tick. A tick where dozens of bots drop combat at once was a spike inside both upkeep and the 42.2 ms gear bucket.

It still runs on that event. The character id spreads a fight or a party change across the second (`bot.charId % 3`). `wearAt` is cleared while the bot is not calm, and chosen again when the fight ends, so a wipe does not equip every bot on the same tick. A prepare while the bot is calm wears on that tick, before `think`. A prepare that lands in a cutscene keeps the request until the bot is calm, then wears within that same second. `prepare` itself is not delayed.

## 3. Gear bag scans — most of the 42.2 ms gear bucket

`ownedMain` (`bot_gear.cpp` line 1366) and `ownedForSlot` (line 1404) walk every gear container and `dynamic_cast` each item. `noteBareWeapon` (line 2488) is called every tick for a party member with an empty main hand (`bot_ai.cpp` line 11353). `holdForWeapon` (line 2596) and `shopWeaponInTown` (line 2520) do the same for a solo or a town party. A hundred or two weaponless bots, at about 0.1–0.3 ms each, is the bulk of the gear bucket. `suitedJob` (line 1476) can do that walk once per unlocked job, on a weapon fallback.

The answer is kept per character, job, level, and slot. `gearStamp` mixes the free-slot counts and each item id, so an add, a remove, or a one-for-one swap drops it at once. The same stamp is trusted for 3 seconds. Putting on a piece leaves the id in the bag, so that does not need a rescan. A stack that only changes quantity keeps the stamp.

## 4. Vendor scans — a few ms average, and a stacked spike

`shopCheapWeapon` (`bot_shop.cpp` line 1337) walks every row of `gByItem` (about 2500 offers in `bot_shops_data.h`) and looks the item up. One call is roughly 0.3–0.8 ms. `shopCheapArmour` (line 1430) does that once per body slot, about 2–5 ms. Callers already waited about a minute between asks (`weaponTryAt`, `earlyBuyAt`), so the minute average is a few ms. A zone full of the same job and level used to repeat the whole walk for each bot.

Both answers are kept for a minute, and only inside the Vana'diel hour and weekday they were scanned. The weapon key is job, level, zone, and the inputs that pick a different item: race, nation, gil cap, skill order, `hereOnly`, and craft ranks. Armour stores the cheapest piece per slot at any gil, then the caller drops a slot that is already full or a price this purse cannot pay. A purse that cannot pay the cheapest piece cannot pay any. Equal prices still break the tie with the first bot's position. A guild that opens or closes is seen as soon as that hour changes. `shopForSupplies` still checks that the vendor is open before it buys.

## 5. The other upkeep calls — a few ms each, every tick

These were already throttled inside, but the call ran for every bot on every tick, and the real work lined up.

- `reviewJob` (`bot_gear.cpp`). After the first stop in town it returns on `jobRolledTown`. Out of town it returns after clearing that flag. Steady cost is a few ms at 579. `ensurePlan` is one SQL until the plan is stored, and that SQL is also in the db bucket (3.9 ms for the whole tick). `takeJob` walks the bag and the vendor table once, on a real change. A login runs it on the first tick of upkeep, before `think`, including a cohort bot that `formParties` does not review. A later stop in town is the 2 second clock, except that a standstill between path legs runs the roll on that tick. `formParties` still calls `reviewJob` for a pool bot so the meet is the new level.
- `sortBags` (line 1944). The inventory walk is every 3 minutes (`nextSort`). Bots that came up together all came due on one tick, about 5–15 ms on that tick and under 0.1 ms of the minute average. The global 3 second gate still applies only when a merge is actually sent.
- `restock` (the 20 second throttle). The body calls `getItemCount`, which walks all 18 containers (`charutils.cpp` line 1724), then builds a script. About 12 bots a tick, about 2–6 ms. A gathering tool set on the trip is granted on the next tick, ahead of the 20 second clock and the 2 second routine clock. `think` sets the request after `restock` on the trip's tick, and the following tick grants it before `think` runs again.
- `linkshellUpkeep` (`bot_linkshell.cpp` line 334, the 30 second throttle at line 343). Settings strings and `findPearl` (line 82). About 8 bots a tick, about 1–3 ms.

All five now run on the same 2 second clock, staggered by `charId`, so about a fifth of the online bots do them on one tick. A login job review, a first standstill in town, and a gathering tool that is waiting are the exceptions: those run on the tick, not the clock. `prepare` is unchanged: it runs on a level change or a regear, the same tick. Its `getItemCount` walks and the lua script are in the prepare bucket when that happens.

## Profile buckets

New parts, appended so the old indexes stay (`bots.h` lines 88–94). The minute line lists them after the old names (`bot_module.cpp` line 783).

| Bucket | What it covers |
| --- | --- |
| review | `reviewJob`, on the 2 second clock, plus a login and a standstill in town |
| prepare | `prepare`, on a level change or a regear |
| wear | `wearOwned`, on a calm prepare, or within a second of a fight or a party change. Also counted in gear |
| starter | the `toStarter` check, including `soloPlace` when it runs |
| sort | `sortBags` |
| restock | `restock` |
| lsupkeep | `linkshellUpkeep` |

Upkeep is still the whole block, so the old 172.9 ms figure stays comparable. The new names are the split. Gear is still `ownedMain`, `wearOwned`, `shopCheapWeapon`, and `shopCheapArmour`.

## Review fixes

- `bot_module.cpp` login review: fixed. `reviewJob` runs on any tick where `jobSeenLogin` is still false, before `think`, instead of waiting out the 2 second slot. A login in town changes job before a gather, a fish, a craft, or a party can use the roll up.
- `bot_gear.cpp` town roll: fixed. `jobRollPending` is the town and walking check, and the module asks it every tick. A bot that stands still for one tick between path legs rolls on that tick.
- `bot_module.cpp` prepare wear: fixed. A prepare while the bot is calm sets `wearAt` to now, so `wearOwned` runs on that tick, before `think` can pull a mob.
- `bot_module.cpp` wear spread: fixed. `wearAt` is cleared whenever the bot is not calm, and the character-id delay is chosen again when the fight or the cutscene ends.
- `bot_gear.cpp` gear stamp: fixed. `gearStamp` mixes each item id in the gear bags, so a trade or a sale that swaps one item for another drops the owned-gear cache on the next look. Gil is not part of the stamp.
- `bot_module.cpp` toStarter during an errand: fixed. Qualifying is checked every tick. During an errand, `starterSpotExists` (cached per level and nation, no navmesh) clears the flag on the tick `soloPlace` would have returned nothing.
- `bot_shop.cpp` guild hours: fixed. A cached weapon or armour answer is kept only while the Vana'diel hour and weekday are the ones it was scanned under, and still for at most a minute. A guild that opens or closes is not reused past that hour.
- `bot_gear.cpp` gather tool: fixed. `grantGatherTool` runs on any tick a trip is waiting for one, so the stack is still there the tick after the trip starts. The comment matches that again.
