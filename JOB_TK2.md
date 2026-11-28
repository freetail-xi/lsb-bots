# Job TK2: the "upkeep" and "gear" tick buckets (2026-11-28)

This worktree is `grok/job-sync` (2d27622). It includes TK's full tick profile. The sync9 soak profile at 579 bots online, for example at 03:12: **avg 263.3 ms = upkeep 172.9 + gear 42.2 + body 33.8 + mob 24.4 + db 3.9 + path 1.8 + rest 1.7 + harem 1.5 + meet 1.4 + settle 0.5 + party 0.2.** Upkeep grows with load: 14 ms at 28 online, 89 at 440, 139–173 at 579. The logic tick is 400 ms.

"Upkeep" is the span at `bot_module.cpp` ~1075. It runs for every online bot on every tick: `reviewJob`, `prepare` (on level or regear), `wearOwned`, the toStarter block, `sortBags`, `restock`, `linkshellUpkeep`. "Gear" is `ownedMain`, `wearOwned`, `shopCheapWeapon` and `shopCheapArmour` (in `bot_gear.cpp` and `bot_shop.cpp`).

## What to do
1. Add sub-spans inside upkeep (`review`, `prepare`, `wear`, `starter`, `sort`, `restock`, `lsupkeep`) to the minute line, so the soak shows which one it is.
2. Without waiting for that, find the per-bot per-tick cost in each (bag walks over every container, vendor-table scans, `ensurePlan`, SQL, string building, item lookups) and make upkeep cheap:
   - Run the routine parts (`reviewJob`, `sortBags`, `restock`, `linkshellUpkeep`, the toStarter check) **once every few seconds per bot, staggered by charId** so the load spreads across ticks. Keep `prepare` on a level change or regear, and `wearOwned` after a fight or party change, within a second.
   - Gear: cache `ownedMain`/`ownedForSlot` per bot until the bag or job changes (an inventory version counter, or a few seconds), and `shopCheapWeapon`/`shopCheapArmour` per (job, level, zone) for a minute.
3. No behaviour a player can see changes, apart from timing of a second or two.
4. Write `JOB_TK2_NOTES.md`: each cost (file:line, estimated ms at 579 bots), the fix, and the new buckets.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result.
