# Job CG notes

Worktree only (`cocien/job-cg-craft-guides`). Nothing was committed or pushed. `settings/bots.lua` was not touched. This machine cannot compile the map server, so the call sites below were checked against the freetail-server headers (`const CItem*` from `xi::items::lookup`, `getReqLvl` / `getSkillType` const on `CItemWeapon`, `GetFishingSkill(CCharEntity*)`, `ForEachChar`, `profile.nation` as `xi::Nation`, `db::preparedStmt` `get<uint32>("ID")`).

Both switches default to false. With `bots.CRAFT_GUIDE` and `bots.FISH_GUIDE` off, `pickSynth` uses today's band scan, `startFishing` still calls `pickWater` before the chance roll, equip and `shopForFishing` take the old path (prefer ids stay 0), and no guide log is printed. Claim rows are only inserted while a switch is on, so the `dropClaims` calls on stop are empty.

## Settings

`settings/bots.lua.example` lines 47–48:

- `CRAFT_GUIDE = false` — read as `settingOr<bool>("bots.CRAFT_GUIDE", false)`.
- `FISH_GUIDE = false` — read as `settingOr<bool>("bots.FISH_GUIDE", false)`.

A missing key stays off. Guide buys use the existing `bots.SHOPPING` flag via `settingOr` (default true when the key is absent, same as today's shop path). The example file sets `SHOPPING = false`, so a copied config will not walk off to buy the one short guide ingredient until shopping is turned on. Guild ingredients still go through `shopForSupplies` in `bot_shop.cpp`. There is no new shop path.

## What changed

### `tools/build_craft_guides.py`

Read-only SQLite mirror (`file:...?mode=ro`, `uri=True`), default `C:/Users/ryneb/llm-cluster/lsb-llm/wiki/bgwiki.db`. Server SQL from the freetail-server path. Standard library only. Re-run:

`python -I tools/build_craft_guides.py C:\Users\ryneb\src\freetail-server`

It writes `bot_craft_guide_data.h`. Mirror date in the header is `meta.last_update` = `2026-11-21T10:47:39Z`.

### `bot_craft_guide_data.h`

Generated. Do not hand-edit. Namespace `bots::craftguide`. `Step` is `{fromLevel, toLevel, recipeId}` with `recipeId` as `uint32_t` (`synth_recipes.ID`). `FishStep` is `{fromLevel, toLevel, zone, fishId, baitId, rodId}`. `ZoneFloor` is the lowest aggressive-mob level in that zone.

### `bots.h`

- `FishTrip` lines 246–251: `guide`, `guideFish`, `guideBait`, `guideRod`, `guideArea`, `guideNudges`. All default 0 / false, so an old trip is unchanged.
- Lines 600–602: `shopForFishing` takes optional `preferRod` and `preferBait` (default 0). `shopSells` reports whether any shop-table NPC stocks the item.

### `bot_shop.cpp` lines 765–839

`shopSells` is `gByItem.contains`. `shopForFishing` with both prefers 0 still buys the cheapest usable rod (else Willow) and bait (else Lugworm). A non-zero prefer is bought only when the bot is not already holding that id and `fishingPiece` accepts it. The buy still ends in `shopForSupplies`.

### `bot_trade.cpp`

- Line 10 includes `bot_craft_guide_data.h`. Line 43 includes `<span>`.
- `Recipe::id` line 177. `loadTradeData` selects `ID` (line 1459) and stores it (line 1471). `gRecipeById` is filled after the vector is complete (lines 1511–1514), so the pointers stay valid.
- Crowd cap lines 193–228: `kGuideRoom = 3`. Claims are guild, fishing area, or recipe. `claimCount` ignores the bot's own char id.
- `gearSlot` line 789 takes `prefer` (default 0). A prefer of 0 skips the extra pass.
- `equipFishing` lines 833–849: a guide trip prefers `guideRod` only when the equipped rod is not usable, and re-equips `guideBait` when the ammo is not that bait.
- `guildKey` / `onlyShort` / `stepsFor` sit just above `pickSynth` (from line 1001). `onlyShort` returns the single missing item id, or 0 when the bot is short zero ids or more than one.
- `pickSynth` line 1078: with `CRAFT_GUIDE` off, the function is the previous scan. With it on, a guild that already has 3 other bots is skipped for that craft (no fallback recipe at the same NPC). Otherwise it takes an in-band guide recipe the bot `canMake`, least crowded under 3, then higher `mainCap`, then lower recipe id. If none is makeable and `SHOPPING` is on, it takes a guide recipe short exactly one item `shopSells` stocks. Otherwise today's in-band scan runs. A guide buy suppresses the second craft for that attempt.
- Startup logs lines 1520–1557, only while the matching switch is on: `bots: guide <craft>: N steps loaded, M dropped`. Loaded means the header id is in `gRecipes` (or, for fish, the fish, rod, bait, and zone are in the loaded tables). Dropped is the generator drop count plus any header row the live tables do not contain.
- `stopFishing` line 1602 and `stopCrafting` line 1998 release that char's claims.
- `beginGuideFish` line 1673. `startFishing` lines 1791–1813 calls it only when `FISH_GUIDE` is on, after one `FISH_CHANCE` roll. Return 1 starts the trip. Return 2 means a shop trip started (`nextFish` is left alone). Return 0 falls through to `pickWater` without a second chance roll. The off path still picks water before the chance roll.
- Arrival nudge lines 1903–1916: a guide spot within 5 yalms of a real fisher moves 8 yalms, up to 4 times, then `stopFishing` with `a player fishing`.
- `startCrafting` lines 2158–2177 buys up to 4 of the one short guide item through `shopForSupplies`. Lines 2247–2255 claim the guild and the recipe when `CRAFT_GUIDE` is on, including a today's-pick fallback, so the cap counts those crafters too.
- `onCraftingTrip` lines 2383–2396 logs `bots: <name> crafts <item> (guide <craft> <from>-<to>)` only after the synth animation starts, and refreshes the claim to the recipe actually sent.

Fish log, from `beginGuideFish`: `bots: <name> fishes <zone> for <fish> (guide)`. That replaces `goes fishing` for a guide trip.

## Steps kept and dropped

Counted at generation against `synth_recipes` with `Desynth = 0` and an empty `content_tag` (1010 such recipes), matched on the normalized result name, item name, and sortname. The recipe kept for a band is the one whose main craft is this skill and whose skill cap is closest to the top of the band, then the lower id. Fishing rows need a fish, rod, bait, and zone the server has. Disabled, quest-only, and key-item fish are dropped.

| Craft | Kept | Dropped |
| --- | ---: | ---: |
| Woodworking | 42 | 12 |
| Smithing | 34 | 50 |
| Goldsmithing | 42 | 37 |
| Clothcraft | 51 | 57 |
| Leathercraft | 35 | 21 |
| Bonecraft | 31 | 23 |
| Alchemy | 26 | 20 |
| Cooking | 0 | 0 |
| Fishing | 81 | 7 |

Cooking is 0 because no wiki title matches `%Cooking%Guide%`. The Catseye cooking table was not used. Cooking stays on today's pick. "Cooking With Kage" was not used.

Woodworking drops: Dogwood Lumber, Vermihumus, Jinko, Feyweald Lumber (Ohgami); Fairweather Fetish, Cabinet, Mithran Fishing Rod, Half Partition, Eight-Sided Pole, Kapor Lumber, Vejovis Wand, Jacaranda Lumber (Catseye).

Smithing drops: Thick Sollerets, Thick Mufflers, Hauberk, Adaman Ingot, Cursed Breeches, Bewitched Mufflers, Cursed Sollerets, Bewitched Breeches, Adaman Chain, Cursed Mufflers, Bewitched Celata, Cursed Celata, Bewitched Hauberk, Cursed Hauberk, Midrium Ingot, Adaman Chain, Titanium Ingot, Bismuth Ingot, Ra'Kaznar Ingot, Damascus Ingot, Beryllium Ingot (Byrthnoth); Karimata Arrowheads, Thick Sollerets, Thick Mufflers, Adaman Ingot, Celata, Cursed Sollerets, Adaman Chain, Cursed Mufflers, Titanium Ingot, Bismuth Ingot, Titanium Bolt Heads, Bismuth Sheet, Gorkhali Kukri, Damascus Ingot, Beryllium Ingot, Niobium Ingot, Sasuke Shuriken (Ohgami); Debahocho, Dark Bronze Ingot, Dark Bronze Sheet, Darksteel Leggings, Katzbalger, Darksteel Nodowa, Thick Mufflers, Adaman Ingot, Adaman Chain, Thokcha Ingot, Wootz Ingot, Bahadur (Catseye).

Goldsmithing drops: Silver Bullet, Hiraishin, Hydro Claws, Hydro Patas, Moblumin Sheet, Shrimp Lantern, Orichalcum Ingot, Muscle Belt, Cursed Handschuhs, Cursed Schaller, Koenig Shield, Verdun (Gatsby); Spark Spear, `:Category:Geode`, `:Category:Avatarite`, Wind Crystal, Orichalcum Ingot, Rhodium Ingot, Cursed Diechlings, Bewitched Diechlings, Cursed Schuhs, Snowsteel, Cursed Handschuhs, Rhodium Ring, Cursed Schaller, Cursed Cuirass, Hepatizon Ingot, Nepenthe Grip (Byrthnoth); Gold Arrowheads, Hydro Patas, Zircon, Platinum Bangles, Orichalcum Ingot, Muscle Belt, Ruby Ring, Koenig Shield, Silver Cassandra (Catseye).

Clothcraft drops are mostly fletching sets the page does not name as one item, plus post-75 cloth the server has no empty-tag recipe for: Red Grass Thread/Cloth, Karakul Thread/Cloth, Cilice, Chapuli Fletchings, Arhat's Hakama, Akaso Thread/Cloth, Foulard, Wyrdweave, Swith Cape, Hexed Cuffs, Sif's Macrame (Ohgami); Red Grs. Thread, Red Grass Cloth, Karakul Thread/Cloth, Colibri Fltchg., Cilice, Peapuk Fltchg., Chapuli Fltchg., Akaso Thread/Cloth, Tulfaire Fltchg., Wyrdweave (community); Karakul Thread/Cloth, Rainbow Headband, Wamoura Silk/Cloth, Rainbow Cape, Wyrdweave, Swith Cape, Spolia Chapeau (Catseye).

Leathercraft drops: Coeurl Mask, Urja Trousers, Coeurl Cesti, Raaz Leather, Dynamic Belt, Aetosaur Gloves, Cursed Pumps, Bewitched Pumps, Hexed Boots, Vexed Boots, Hexed Tekko, Vexed Kote, Hexed Hakama, Vexed Hakama, Hexed Hose, Vexed Hose (Yeager); Raptor Strap, Coeurl Mantle, Coeurl Jerkin, Tiger Mask, Panther Mask (Catseye).

Bonecraft drops: Shell Powder, Carapace Powder, Beetle/Fang/Horn/Scorpion/Demon/Marid Tusk Arrowheads, Ladybug Ring, Beast Horn, Coral Hairpin (Ohgami); Carapace Powder, Beetle/Horn/Scorpion/Demon/Marid Tusk Arrowheads, Beast Horn, Marid Ring, Dragon Mask, Carapace Helm, Scorpion Helm, Chronos Tooth (Catseye).

Alchemy drops: Tsurara, Yellow Txt. Dye, Dragon Blood, Mamushito, Ice Shield, Panacea, Cantarella, Ephedra Ring, Azure Cermet (CubsWoo); Tsurara (community); Tsurara, Cornstarch, Yellow Textile Dye, Stun Kukri, Holy Leather, Mamushito, Icarus Wing, Ice Shield, Ephedra Ring, Sun Water (Catseye).

Fishing drops (7):

- CatseyeXI/Fishing Guide: Pashhow Marshlands (S) for Gerrothorax (gated `(S)` zone).
- Community Fishing Guide: Mog Garden for Moat Carp, Sih Gates for Pterygotus (gated), Lik and Gugrusaurus (key item or quest fish).
- The Quest Completionist's Guide to Fishing: Mog Garden for Moat Carp (gated), and the Bladefish line that names no bait. The Bladefish line that names Slice of Bluetail is kept.

38 zone floors were written. West Ronfaure (100) is 3. Zeruhn Mines (172) is 0.

## Pathing and interaction

These are in the generator or in `bot_trade.cpp`, as noted.

1. Aggro. `kZoneFloor` is the minimum spawn level of templates with `behaviors.aggressive: true`, skipping `notorious`, `scripted`, `event`, `fished`, `pet`, and `ally` templates and `*_fished` names. At runtime a fish step is skipped when that floor is more than 5 above the bot's combat level (`GetMLevel()`). A floor of 0 does not skip. Mission and key-item spots are dropped at generation: zone names containing dynamis, abyssea, escha, reisenjima, promyvion, provenance, walk of echoes, mog garden, sacrarium, phomiuna, altaieu, huxzoi, ru hmet, lufaise, misareaux, tavnazian, western/eastern Adoulin, ceizak, yahse, hennetiel, morimar, yorcia, marjami, kamihr, the Sih/Moh/Dho/Woh gates, cirdas, rakaznar, and any name ending in `_[S]`. ToAU cities such as Nashmau are kept. Fish with `required_keyitem`, `quest_only`, or `disabled` set are dropped.

2. Crowd. At most 3 bots per guild NPC and per fishing sub-area (`kGuideRoom`). The same cap applies per guide recipe, so extra crafters take another recipe in the band. The pick is the least crowded option under 3. A tie keeps the earlier fishing-guide row, or the higher craft cap then the lower recipe id. A craft guild is one NPC, so a 4th bot cannot stand at that NPC for "the next recipe". That bot tries its other craft. If both guilds are full it rests, and it does not fall back onto today's recipe at the full guild. Fallback trips still claim the guild while `CRAFT_GUIDE` is on, so they count toward the 3.

3. Real fishers. A guide spot is accepted only when no real player (not a pool bot) is fishing within 5 yalms. On arrival the check runs again. The stand point then shifts 8 yalms, up to 4 times, and the trip stops with `a player fishing`. An unloaded zone has no players on this map, so the check does not refuse the trip. `nearRealPlayer` treats a null zone as near; the fishing check does not, or travel into an unloaded zone would always be refused.

4. Shopping. The one short guide ingredient, and guide bait or rod the bot does not hold, use `shopForSupplies` / `shopForFishing`. No new shop code.

## Assumptions

- Item names are matched by lowercasing, stripping apostrophes and periods, and turning underscores and hyphens into spaces. Wiki "Insect Ball" matches sortname `insect_ball` (Ball of Insect Paste, 16998). "Comp. Fishing Rod" matches Composite Fishing Rod. "Sliced Cod" matches Slice of Cod. "Lu Shang's F. Rod" matches Lu Shang's Fishing Rod.
- A band written as level 1 is stored as 0 so a skill of 0 matches. Byrthnoth's single levels stay `from == to`. Ohgami "Test Item Level N" becomes N through N+2. CubsWoo `??-hi` becomes `max(0, hi-16)` through hi. Catseye natural-cap rows become sequential bands from the previous cap to this cap. Exact duplicate `(from, to, recipeId)` rows are removed. Overlapping bands from different guides are all kept. At runtime the first chosen step supplies the log band.
- One rod per fish step: the first known rod in the row, else the May Break Rod (Cave Cherax uses Lu Shang's). Each zone and bait pair is its own step. The quest guide's default rod is Halcyon below 50 and Lu Shang's from 50, unless the line names a rod. The Selbina–Mhaura ferry is both Ship bound for Selbina and Ship bound for Mhaura. Community "90-Onward" is 90–110.
- Zones whose everyday mobs omit `aggressive: true` get floor 0. Zeruhn's only aggressive templates are scripted notorious monsters, so they are excluded and the floor is 0. The level check will not skip that zone.
- Fishing skill for the band is `fishingutils::GetFishingSkill` (skill plus the FISH mod). Combat level for rods, bait, and aggro is `GetMLevel()`.
- Spread is least-crowded, so bots do not fill the first option to 3 before using the next.
- A guide craft buy that cannot start a shop trip rests on that gap instead of switching to today's recipe on the same attempt. The next attempt can still fall through when shopping is off or the short item is not in the shop table.
- `recipeId` is `uint32_t` because cooking ids would pass 65535. Current kept ids fit in `uint16`, but the column is the full `synth_recipes.ID`.

## Test plan for M1RV

This tree was not compiled here.

1. Leave `CRAFT_GUIDE` and `FISH_GUIDE` at false. Restart map. Startup has the usual `bots: trade data:` line and no `bots: guide` line. A crafter and a fisher log `goes crafting` and `goes fishing` and pick the same kind of recipe and water they do on the parent branch.
2. Set `CRAFT_GUIDE` true and restart. Eight lines, one per craft. Cooking is `0 steps loaded, 0 dropped`. The other counts match the table above when the live `synth_recipes` match the SQL this header was built from.
3. Smithing skill 0–4, crystal and ingredients for Bronze Sheet (recipe 10008) in the bag. The bot walks to its nation smith guild and, once the synth animation starts, logs `crafts Bronze Sheet (guide smithing 0-4)`.
4. Same bot, missing exactly one ingredient that an NPC sells, `SHOPPING` true. It shops through the existing supply trip, then crafts. With `SHOPPING` false it uses today's in-band recipe instead of the guide buy.
5. Four smiths who can all make the same guide recipe. Three claim that guild. The fourth uses its other craft, or rests with `nothing to craft in the skill band` when that guild is full too. A cooking bot still uses today's pick.
6. Set `FISH_GUIDE` true. A bot with fishing skill 0–7, combat level at least 8 (West Ronfaure floor 3, plus 5), and Little Worm or the gil to buy it, logs `fishes West Ronfaure for Crayfish (guide)` and travels with the existing zone path. Skill 7–11 with Insect Ball logs Moat Carp. A bot whose combat level is more than 5 under a zone floor does not take that zone (Boyahda floor 62 needs combat 57 or higher).
7. Stand a real character fishing within 5 yalms of the guide spot. The bot shifts the stand point, and after four shifts stops with `a player fishing`. A fourth bot on that same fishing sub-area takes another spot in the band.
8. Turn both switches off and restart. Guide logs and guide trips stop. Claims from the previous process are gone.
