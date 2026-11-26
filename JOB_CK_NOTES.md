# Job CK notes

Worktree only. Nothing was committed or pushed. `settings/bots.lua` was not touched. This machine cannot compile the map server. The new `pickSynth` check uses `mainCap` (already `const Recipe&`) and `levelOf` (`RealSkills.skill / 10`). No new include. `CRAFT_GUIDE` stays off by default (`settingOr<bool>("bots.CRAFT_GUIDE", false)`). With it off, `pickSynth` never reads the cooking steps.

## What changed

### `tools/build_craft_guides.py`

Cooking is no longer skipped. The same keep rule as the other crafts: `Desynth = 0`, empty `content_tag`, cooking is the main skill, and the recipe whose cooking cap is closest to the top of the band (then the lower id). A band written as level 1 is stored as 0.

- Line 492: Catseye's cooking table is parsed with the other crafts. It was the only craft that function skipped.
- Lines 510–527: `link_name` and `parse_cooking_ranks`. Rank rows are `|8-10` / rank / item, from Kage's cap-test table and from the rank table on `Cooking`.
- Lines 530–542: `parse_kage`. Each `===Levels X-Y===` block adds the result in the `colspan="3"` header, including the alternate in that block (San d'Orian Tea, Flounder Meuniere). San d'Orian Tea is an empty-tag synth. Flounder Meuniere is only tagged TOAU and COP, so it is one of the drops below.
- Lines 545–564: `parse_cooking_catalog`. Each `== Rank (lo-hi) ==` section on `Cooking` is a band. Each `{{Item Synth}}` with `Craft Name=Cooking` contributes its NQ result. A desynth block would be dropped on purpose. The page has none.
- Lines 694–696 call those parsers after Catseye. Fishing is unchanged.

Guild-point rows on `Cooking` (Patissier, Noodle Kneading, Raw Fish Handling, Stewpot Mastery, Chef's gear, Way of the Culinarian, and the rest of that table) are not synth steps. They are bought with guild points. No kept cooking recipe has a `KeyItem`. Bots do not earn or spend guild points. `canMake` already refuses a recipe whose key item is missing; that case does not come up for these steps.

Desynthesis is not a guide step. The generator still ignores `Desynth != 0`, and `loadTradeData` still loads `WHERE Desynth = 0`. The bot sends `GP_CLI_COMMAND_COMBINE_ASK`, which is a synthesis. `doSynthSkillUp` in `synthutils.cpp` uses a flat desynth rate and a different break rule; that path is not used.

Re-run: `python -I tools/build_craft_guides.py C:\Users\ryneb\src\freetail-server`

Mirror `meta.last_update` is still `2026-11-21T10:47:39Z`. Empty-tag synth rows are still 1010.

### `bot_craft_guide_data.h`

Generated. Cooking comments are lines 4–5. `kCookDropped` is line 330. The 126 steps are lines 332–457.

### Header diff

`git diff` on this file has two hunks.

1. The guide-title comment now names `Cooking With Kage` and `Cooking`. The old sentence that cooking had no `%Cooking%Guide%` page is replaced by the two cooking comments (sources, and that desynth rows and guild-point key items are not steps).
2. `kCookDropped = 0` and the empty `kCook` array are replaced by `kCookDropped = 402` and 126 steps.

No other `Step`, `FishStep`, or `ZoneFloor` line changed. Kept and dropped counts for the other crafts match Job CG: woodworking 42/12, smithing 34/50, goldsmithing 42/37, clothcraft 51/57, leathercraft 35/21, bonecraft 31/23, alchemy 26/20, fishing 81/7, 38 zone floors.

### `bot_trade.cpp` lines 1130–1136

Inside the `CRAFT_GUIDE` loop, after the guide band matches and the recipe id is loaded, the pick continues when `mainCap` is negative or `cap > level + 10`. That recipe is neither crafted nor shopped for. The off path does not run this loop.

The guide band is not enough on its own. Overlapping bands are kept, and two existing steps sit more than 10 above the bottom of their band:

- Clothcraft `0-1`, recipe 30507, Cotton Cloth, cap 12. A skill of 0 or 1 is inside the band and 11 or 12 under the cap.
- Alchemy `48-64`, recipe 63020, Divine Sword, cap 64. A skill of 48 is inside the band and 16 under the cap. The check allows it from skill 54 (`64 <= 54 + 10`).

Cooking's own bands never put a cap more than 10 above the bottom of that band. The check still applies, so a later overlap cannot select one.

On this server a synthesis at difficulty 11 (recipe level 11 above real skill, before gear mods) has a 0% success rate before `SYNTH_SUCCESS_RATE`: `80 - 10 * (difficulty - 3)` in `calculateSynthResult`. Era skill-up (`CRAFT_MODERN_SYSTEM` off) also requires the recipe level to be above the skill. The check uses the same window as `inBand`'s upper bound (`cap <= level + 10`) and does not require `cap >= level`, because a guide band is allowed to run a little past the cap (Kage's orange juice is 7–17 with cap 10).

Startup logging is unchanged. Line 1548 reports `bots: guide cooking: N steps loaded, M dropped` from `kCook` and `kCookDropped`. With this header and the same `synth_recipes` rows, that is `126 steps loaded, 402 dropped`. The craft log is still line 2503: `bots: <name> crafts <item> (guide cooking <from>-<to>)`.

## Cooking kept (126 steps)

Same recipe can appear in more than one band (Kage, Catseye, and the rank list). Cap is the cooking column of the kept id.

| Band | Id | Cap | Result |
| --- | ---: | ---: | --- |
| 0-10 | 70005 | 2 | Roasted Corn |
| 0-10 | 70008 | 3 | Peeled Crayfish |
| 0-10 | 70013 | 5 | Pebble Soup |
| 0-10 | 70015 | 6 | Grilled Hare |
| 0-10 | 70016 | 6 | Hard-boiled Egg |
| 0-10 | 70019 | 7 | Peeled Lobster |
| 0-10 | 70021 | 8 | Salmon Sub Sandwich |
| 0-10 | 70025 | 9 | Boiled Crayfish |
| 0-10 | 70026 | 9 | Pet Food Alpha Biscuit |
| 0-10 | 70027 | 10 | Orange Juice |
| 3-4 | 70012 | 4 | Hard-boiled Egg |
| 4-10 | 70027 | 10 | Orange Juice |
| 7-17 | 70027 | 10 | Orange Juice |
| 8-10 | 70021 | 8 | Salmon Sub Sandwich |
| 10-14 | 70510 | 14 | Tortilla |
| 11-20 | 70504 | 11 | Sardine |
| 11-20 | 70507 | 12 | Honey |
| 11-20 | 70508 | 13 | Dried Marjoram |
| 11-20 | 70509 | 13 | Cod |
| 11-20 | 70510 | 14 | Tortilla |
| 11-20 | 70514 | 15 | Bluetail |
| 11-20 | 70517 | 16 | Roast Mushroom |
| 11-20 | 70521 | 17 | Moat Carp (slice) |
| 11-20 | 70522 | 17 | Roast Mutton |
| 11-20 | 70524 | 18 | Pea Soup |
| 11-20 | 70526 | 19 | Pet Food Beta Biscuit |
| 11-20 | 70527 | 19 | Roast Carp |
| 11-20 | 70530 | 20 | Apple Juice |
| 11-20 | 70531 | 20 | Selbina Butter |
| 14-20 | 70530 | 20 | Apple Juice |
| 14-20 | 70531 | 20 | Selbina Butter |
| 17-25 | 70521 | 17 | Moat Carp (slice) |
| 18-20 | 70524 | 18 | Pea Soup |
| 20-22 | 71004 | 22 | Baked Popoto |
| 21-30 | 71001 | 21 | Roast Pipira |
| 21-30 | 71004 | 22 | Baked Popoto |
| 21-30 | 71007 | 23 | Baked Apple |
| 21-30 | 71008 | 23 | Goblin Chocolate |
| 21-30 | 71009 | 24 | Puls |
| 21-30 | 71013 | 25 | Vegetable Soup |
| 21-30 | 71015 | 26 | Meat Jerky |
| 21-30 | 71017 | 27 | Boiled Crab |
| 21-30 | 71021 | 28 | Vegetable Gruel |
| 21-30 | 71022 | 29 | Dhalmel Steak |
| 21-30 | 71023 | 29 | Insect Paste |
| 21-30 | 71025 | 29 | Smoked Salmon |
| 21-30 | 71026 | 30 | Pineapple Juice |
| 22-29 | 71023 | 29 | Insect Paste |
| 25-32 | 71026 | 30 | Pineapple Juice |
| 28-30 | 71021 | 28 | Vegetable Gruel |
| 29-34 | 71518 | 34 | Iron Bread |
| 31-40 | 71503 | 31 | Rice Ball |
| 31-40 | 71504 | 31 | Sardine Paste |
| 31-40 | 71507 | 32 | Acorn Cookie |
| 31-40 | 71509 | 32 | Roast Trout |
| 31-40 | 71512 | 33 | Trout Paste |
| 31-40 | 71513 | 33 | Nebimonite Bake |
| 31-40 | 71517 | 34 | Black Bread |
| 31-40 | 71518 | 34 | Iron Bread |
| 31-40 | 71521 | 35 | Mushroom Soup |
| 31-40 | 71522 | 35 | Meatball |
| 31-40 | 71526 | 36 | Windurst Salad |
| 31-40 | 71527 | 37 | Bubble Chocolate |
| 31-40 | 71533 | 38 | Jack-o'-Lantern |
| 31-40 | 71534 | 38 | Meat Mithkabob |
| 31-40 | 71541 | 40 | Melon Juice |
| 38-40 | 71534 | 38 | Meat Mithkabob |
| 40-42 | 72007 | 42 | Pie Dough |
| 40-47 | 72015 | 44 | White Bread |
| 41-50 | 72001 | 41 | Apple Vinegar |
| 41-50 | 72007 | 42 | Pie Dough |
| 41-50 | 72010 | 43 | Tomato Juice |
| 41-50 | 72015 | 44 | White Bread |
| 41-50 | 72030 | 46 | Pickled Herring |
| 41-50 | 72038 | 48 | Tomato Soup |
| 41-50 | 72039 | 49 | Cinna-cookie |
| 41-50 | 72045 | 49 | Garlic Cracker |
| 41-50 | 72046 | 49 | Fish Mithkabob |
| 41-50 | 72048 | 50 | Apple Pie |
| 41-50 | 72052 | 50 | Grape Juice |
| 42-48 | 72037 | 48 | Apple Pie |
| 47-55 | 72052 | 50 | Grape Juice |
| 48-50 | 72048 | 50 | Apple Pie |
| 48-50 | 72052 | 50 | Grape Juice |
| 51-60 | 72504 | 52 | Batagreen Saute |
| 51-60 | 72505 | 52 | Crayfish Paste |
| 51-60 | 72512 | 53 | Bretzel |
| 51-60 | 72513 | 53 | Eel Kabob |
| 51-60 | 72516 | 54 | Carp Sushi |
| 51-60 | 72519 | 54 | Icecap Rolanberry |
| 51-60 | 72523 | 55 | Beaugreen Saute |
| 51-60 | 72536 | 57 | Egg Soup |
| 51-60 | 72548 | 59 | Spicy Cracker |
| 51-60 | 72552 | 60 | Ginger Cookie |
| 51-60 | 72557 | 60 | Yagudo Drink |
| 55-61 | 72557 | 60 | Yagudo Drink |
| 56-60 | 72557 | 60 | Yagudo Drink |
| 58-60 | 72557 | 60 | Yagudo Drink |
| 60-61 | 73004 | 61 | Stone Cheese |
| 61-68 | 73045 | 68 | Colored Egg |
| 61-70 | 73004 | 61 | Stone Cheese |
| 61-70 | 73013 | 63 | Sausage |
| 61-70 | 73019 | 64 | Blackened Frog |
| 61-70 | 73020 | 64 | Melon Pie |
| 61-70 | 73033 | 65 | Pumpkin Soup |
| 61-70 | 73039 | 66 | Sausage Roll |
| 61-70 | 73042 | 67 | Raisin Bread |
| 61-70 | 73045 | 68 | Colored Egg |
| 61-70 | 73049 | 68 | Herb Quus |
| 61-70 | 73054 | 69 | Mutton Tortilla |
| 61-70 | 73058 | 70 | San d'Orian Tea |
| 62-68 | 73045 | 68 | Colored Egg |
| 68-70 | 73042 | 67 | Raisin Bread |
| 68-74 | 73058 | 70 | San d'Orian Tea |
| 71-80 | 73521 | 75 | Celerity Salad |
| 71-80 | 73529 | 76 | Rarab Meatball |
| 71-80 | 73535 | 77 | Sopa de Pez Blanco |
| 71-80 | 73537 | 77 | Whitefish Stew |
| 71-80 | 73539 | 78 | Blackened Newt |
| 78-80 | 73537 | 77 | Whitefish Stew |
| 81-86 | 74039 | 86 | Marron Glace |
| 81-90 | 74015 | 82 | Emperor Roe |
| 81-90 | 74039 | 86 | Marron Glace |
| 81-90 | 74045 | 88 | Coeurl Saute |
| 81-90 | 74052 | 90 | Vampire Juice |
| 82-92 | 74039 | 86 | Marron Glace |

Carrot Broth is not in this list. The only synth named Carrot Broth is id 70007, cap 3, `content_tag` `ROTZ` (the beastmaster jug). The empty-tag rule drops it. A skill of 0 in the 0–10 band takes the highest makeable cap, which is Orange Juice (70027, cap 10) when the oranges and a water crystal are in the bag.

## Cooking dropped (402)

402 failed `add_craft` calls. None of them are desynth rows. A name is dropped when this server has no empty-tag synth whose main skill is cooking.

Catseye cooking table, 11. All exist only with a content tag, except Fried Pototo, which has no `synth_recipes` row (Fried Popoto is a different, SOA-tagged synth):

- Carrot Broth (ROTZ), Ulbuconut Milk (SOA), Orange au Lait (ROTZ), Mulsum (ROTZ), Apple au Lait (ROTZ), Pear au Lait (ROTZ), Chocomilk (ROTZ), Pamama au Lait (ROTZ), Fried Pototo (no row), Dawn Mulsum (ABYSSEA), Dragon Fruit au Lait (ABYSSEA).

Cooking With Kage, 9:

- Seafood Stew (ROTZ and TOAU), Sprightly Soup (ABYSSEA), Carrot Broth (ROTZ), Ulbuconut Milk (SOA), Pear au Lait (ROTZ), Pamama au Lait (ROTZ), Dawn Mulsum (ABYSSEA), Flounder Meuniere (TOAU and COP), Miso Ramen Soup (ROV).

The `Cooking` rank lists, 382 events, 341 names. Each result's only synth has a content tag (`ROTZ`, `TOAU`, `WOTG`, `COP`, `SOA`, `ABYSSEA`, `ROV`, or `TVR`), or the name is not a `synth_recipes` row at all. The names with no row are Konjak, Pet Food Gamma, Chikuwa, Pet Food Epsilon, Loach Slop, Pepperoni Pizza, Ham and Ch. Crepe, Adoulin Soup, C. Grasshopper Broth, Octopus Sushi, Popo. con Queso, Witch Nougat, Oden, Seafood Gratin, Omelette Sandwich, Fisherman's Feast, R. Pickled R. Tail, Gyudon, Altana's Repast, and Cooking Set 25, 45, 65, 70, 75, 80, 85, 90, and 95. The rest of the 341 are the tagged synths (Worm Paste, Yogurt, the pet broths, the post-75 foods, and the same Kage and Catseye names above).

## Ingredients `shopSells` does not cover

`shopSells` (`bot_shop.cpp` 765–767) is `gByItem.contains`, filled from `bot_shops_data.h`. These ingredient ids of the kept recipes are absent. The guide buy path will not shop for them.

Crystals: Fire 4096, Ice 4097, Wind 4098, Earth 4099, Lightning 4100, Water 4101, Dark 4103. The shop table has no crystal offer. A cook who is short a crystal cannot buy it through `shopSells`.

Fish and seafood: Bastore Sardine 4360, Bastore Bream 4461, Nebimonite 4361, Shining Trout 4354, Forest Carp 4289, Pipira 4464, Tiger Cod 4483, Nosteau Herring 4482, Black Eel 4429, Black Sole 4384, Cheval Salmon 4379, Gold Lobster 4383, Copper Frog 4515, Elshimo Newt 4579, Kaplumbaga 5464, Morinabaligi 5462, Quus 4514.

Meat: Hare 4358, Giant Sheep 4372, Dhalmel 4359, Land Crab 4400, Rarab Tail 4444, Lynx 5667, Ziz 5581.

Gathered or otherwise not on a shop row: Acorn 4504, Buburimu Grapes 4503, Gausebit Wildgrass 534, Windurstian Tea Leaves 635, Coral Fungus 4450, Crawler Egg 4357, Cupid Worm 2203, Danceshroom 4375, Eggplant 4388, Flint Stone 768, Frost Turnip 4382, Ginger Root 617, Bay Leaves 623, Sunflower Seeds 4505, Beeswax 913, King Truffle 4386, Ogre Pumpkin 630, Scream Fungus 4447, Fresh Marjoram 1522, Vomp Carrot 5607, Wild Onion 4387, Yagudo Cherry 4445, Ronfaure Chestnut 639.

Made, not sold: Stone Cheese 4460, Tomato Juice 4425, Sausage 4578. Those are also cooking results, so a cook keeps them as materials (below).

These four are in the shop table, so `shopSells` is true, and every offer has a cooking guild rank (`skill` 56, `data/enums/skill_type.yaml`). `rankOk` (`bot_shop.cpp` 135–141) requires `RealSkills.rank[56] >= rank`, so a bot under that rank cannot buy them:

- Honey 4370, rank 1
- Maple Sugar 627, rank 1
- Selbina Butter 615, rank 3
- Gelatin 1111, rank 4

San d'Orian carrots, oranges, pineapple, flour, rock salt, distilled water, milk, and the other produce that is not in the list above are on an unranked shelf.

## Selling the results

No kept result is flagged Exclusive or Rare, and none has `NoAuction` or an AH category of 0. Those flags do not block any cooking guide product.

`bazaarOffer` is set by the existing activity end, not by a cooking-specific path. `onCraftingTrip` returns false after `stopCrafting`. `runActivity` for `Activity::Craft` (`bot_ai.cpp` 3969–3972) then calls `stopActivity`, which calls `noteBazaarStock` for a craft trip (`bot_ai.cpp` 2011–2013). `noteBazaarStock` (`bot_shop.cpp` 1757–1794) sets `bazaarOffer` when a listable stack quotes above 0. `picked.guide` only adds the guide log and the claim. A normal end (`N synths`, `no materials`, `15 minutes`) is not in `skipOffer`. The hunt path with `ACTIVITIES` off still does not call `noteBazaarStock` for any craft, guide or otherwise.

`listsItem` refuses `ITEM_WEAPON` and this bot's own craft materials. These kept results are `ItemType::Weapon` (item_basic type 7), so an ordinary bazaar will not list them. `blocked` in `bot_auction.cpp` does not refuse a weapon, and these have an AH category and a BaseSell, so the AH can post them:

Peeled Crayfish, Peeled Lobster, Pet Food Alpha Biscuit, Sardine, Cod, Bluetail, Moat Carp, Pet Food Beta Biscuit, Insect Paste, Sardine Paste, Trout Paste, Meatball, Crayfish Paste.

These results are ingredients of an empty-tag cooking recipe, so `ownsCraftMaterial` is true for a cook. The bazaar will not list them. The AH keeps `bots.AH_KEEP` (default 3) and can post the surplus:

Tortilla, Honey, Dried Marjoram, Selbina Butter, Smoked Salmon, Black Bread, Pie Dough, Apple Vinegar, Tomato Juice, Grape Juice, Stone Cheese, Sausage.

Everything else in the kept table is ordinary food. The bazaar lists it, and the AH posts it, once the trip ends and the quote is above 0. Orange Juice (4422) is the clean check: usable, not a cooking ingredient, BaseSell above 0, no Ex or Rare flag.

## Test plan for M1RV

This tree was not compiled here.

1. Leave `CRAFT_GUIDE` false. Restart. Startup has `bots: trade data:` and no `bots: guide` line. A cook still uses today's in-band pick.
2. Set `CRAFT_GUIDE` true and restart. Eight guide lines. Cooking is `126 steps loaded, 402 dropped`. The other seven crafts and fishing match the CG counts when the live `synth_recipes` match the SQL this header was built from.
3. Cooking skill 0–4, four Saruta Oranges and a Water Crystal in the bag. The bot walks to the cooking guild and, once the synth animation starts, logs `crafts Orange Juice (guide cooking 0-10)`. Carrot Broth is not chosen.
4. Same bot, short exactly one ingredient an unranked NPC sells (a Saruta Orange), `SHOPPING` true, crystal already in the bag. It shops through the existing supply trip, then crafts. Short a Water Crystal: `shopSells` is false, so the guide buy does not take that gap. With `SHOPPING` false it uses today's in-band recipe.
5. Cooking skill 0 with Cotton Cloth's ingredients on a clothcrafter, or alchemy skill 48 with Divine Sword's ingredients. The guide does not pick Cotton Cloth (cap 12) or Divine Sword (cap 64). Divine Sword can be a guide pick once alchemy is 54–64 and the other guide rules pass.
6. A cook who finishes a trip of Orange Juice, with `BAZAAR` on and the activity system running, gets `bazaarOffer` set. Peeled Crayfish and Grape Juice do not, for the weapon and craft-material reasons above. No kept product is Ex or Rare.
7. Turn `CRAFT_GUIDE` off and restart. The cooking guide line and the guide craft log stop.
