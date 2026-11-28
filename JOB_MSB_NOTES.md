# JOB_MSB notes

Conflicts were resolved in place and staged. Nothing was committed. `settings/bots.lua` was not touched. The game was not launched.

1. `settings/bots.lua.example`: kept `GOALS` and `GOALS_LOG_BOT` (HEAD) and `NATURAL_MAGIC` (job NM). The `FRESH_START` comment already names `SUBJOB_QUEST` and that `NATURAL_MAGIC` is forced on. Each settings key appears once.
2. `bots.h` `freshStartOn` comment: kept the subjob-quest switch and the sentence that `FRESH_START` forces `NATURAL_MAGIC` on.
3. `bots.h` switches: both `goalsOn()` and `naturalMagicOn()`.
4. `bots.h` `Bot` fields: the weapon, armour, and shop-charge fields, and the scroll fields (`learnSpell`, `learnItem`, `learnSent`, `scrollSkip`, `scrollNoted`, `blueMagicNoted`).
5. `bots.h` shop declarations: `shopCheapWeapon`, `shopCheapArmour`, `settleCharge`, and `shopGilBudget`, `cheapestShelf`, `supplyShelf`.
6. `bot_shop.cpp`: those six definitions, one of each. `shopCheapArmour` and `supplyShelf` each have their own closing brace.
7. `bot_ai.cpp` `considerWants`: `PLAYER_ITEMS` off returns `considerScrolls` and does not shop gear. `PLAYER_ITEMS` on still runs `claimMainWeapon` before the gear, ammo, and medicine wants. `considerScrolls` runs once more at the end of that path when `NATURAL_MAGIC` is on.

Also checked, not a conflict hunk: one `considerWants`, one `considerScrolls`, one `readScroll`. The two `readScroll` calls in `think` are the bag read before a trip and the read after a shop returns. The two `considerScrolls` calls do not both run on one tick. `prepare` still skips `learnSpells`, `setBlueMagic`, `capAllSkills`, and Corsair rolls only while `naturalMagicOn()`.
