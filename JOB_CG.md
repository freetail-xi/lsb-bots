# Job CG: crafters and fishers follow the bg-wiki guides

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Crafting and fishing are in `bot_trade.cpp`: see `Recipe`, `gRecipes`, `inBand`, `canMake`, `gapOf`, `pickSynth`, and the fishing code around `startFishing`. Shopping for ingredients is in `bot_shop.cpp` (Job SH). The camp table is a working example of the same idea: `tools/build_camps.py` generates `bot_camps_data.h`.

## The owner's direction
Bots should follow some of the crafting guides on bg-wiki, as they already follow leveling guides for camps. Off by default behind its own setting.

## The source
A local bg-wiki mirror: `C:\Users\ryneb\llm-cluster\lsb-llm\wiki\bgwiki.db` (SQLite). Table `pages(title, ns, text BLOB, touched)`. `text` is zlib-compressed wikitext (`zlib.decompress`). `redirects(title, target)`. Open it read only (`file:...?mode=ro`, `uri=True`).

Guides to use (check each one, and use those that give a level-by-level path):
- Smithing Guide by Byrthnoth, Post 70 Smithing Guide by Ohgami
- Goldsmithing Guide by Gatsby, Goldsmithing Guide by Byrthnoth
- Clothcraft Guide by Ohgami, Community Clothcraft Guide
- Leathercraft Guide by Yeager
- Bonecraft Guide by Ohgami
- Woodworking Guide by Ohgami
- Alchemy Guide by CubsWoo, Community Alchemy Guide
- CatseyeXI Crafting Guide (a level-75 private server, so the best fit for this era)
- Cooking: search `pages` for a cooking guide (title LIKE '%Cooking%Guide%'); if none, cooking keeps today's pick
- Fishing: CatseyeXI/Fishing Guide, Community Fishing Guide, The Quest Completionist's Guide to Fishing

The guides are partly modern era. **Every recipe must exist in this server's `synth_recipes`** (`sql/synth_recipes.sql`, with an empty `content_tag`, as `bot_trade.cpp` loads it), matched by result item name through `sql/item_basic.sql`. Drop any step the server doesn't have, and say how many were dropped per craft in the notes. Fishing steps must name a fish, rod, bait and zone the server has (`sql/fishing_*.sql`).

## What to build
1. `tools/build_craft_guides.py`: reads the mirror and the server SQL, writes `bot_craft_guide_data.h`. For each craft: a list of `{ fromLevel, toLevel, recipeId (synth_recipes.ID) }`, with several recipes per band where the guide offers choices. For fishing: `{ fromLevel, toLevel, zone, fishId, baitId, rodId }`. Header comment: the guide titles used and the date of the mirror (`meta.last_update`). The script must be re-runnable, deterministic, and use only the standard library.
2. Run it and commit nothing. Leave the generated header in the tree.
3. `CRAFT_GUIDE` (default false): `pickSynth` first tries the guide recipes for the bot's level in that craft (still through `canMake`, `gapOf`, and the shop path), and falls back to today's pick if none fits. Prefer a guide recipe the bot can make, then one short one item it can buy at an NPC.
4. `FISH_GUIDE` (default false): a fisher picks a guide spot for its fishing level, travels there (the existing travel and fishing-area code), and uses the guide's bait if it holds or can buy it. Otherwise it fishes as today.
5. **Pathing and interactions, thought through ahead of time** (write them down even where you don't code them):
   - A guide may send a bot to a guild or zone it can't reach safely at its level. Skip spots where the zone's mobs that aggro are more than 5 levels above the bot's combat level (use `mobs.yaml` and the aggro flags), or that need a mission/key item.
   - Several bots on the same guide step crowd the same guild NPC or fishing spot. Spread them: at most 3 bots per guild NPC and per fishing sub-area, others take the next recipe or spot in their band.
   - Never take a fishing spot within 5 yalms of a real player who is fishing.
   - Ingredients bought at a guild: reuse SH; don't add a new shop path.
6. Logs: `bots: <name> crafts <item> (guide <craft> <from>-<to>)`, `fishes <zone> for <fish> (guide)`, and one startup line per craft with the number of guide steps loaded and dropped.
7. Settings: add `CRAFT_GUIDE` and `FISH_GUIDE` to `settings/bots.lua.example`, read with `settingOr`.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while both switches are off.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke an earlier build.
- When done, write `JOB_CG_NOTES.md`: the changes with line numbers, the settings, the steps kept and dropped per craft, the pathing and interaction notes from step 5, assumptions, and a test plan for M1RV.
