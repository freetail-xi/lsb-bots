# Job BS notes

`bots.BST_SOLO` defaults to false in `settings/bots.lua.example`. Off, parties, camps, and Call Beast stay as they were. The Beastmaster unlock for a pool card is `PLAYER_JOBS` (or `FRESH_START`), not this switch.

A soloer is a BST main at level 30 or higher, with the job unlocked, while the switch is on. It does not seek, lead, or accept a pool-bot invite. A real player's invite is still accepted. In that party it keeps a jug out and does not charm the camp unless the player says "charm" (with the bot's name).

## What the server does

Charm is `scripts/actions/abilities/charm.lua`, which calls `scripts/globals/job_utils/beastmaster.lua`.

- `getCharmChance` (includeMods true, the Charm roll rather than Gauge): 0 when the target is not charmable (`MOBMOD_CHARMABLE == 0`) or already has a master. Otherwise `50 - CHARMRES`. When the BST job level is under the target, subtract `3 * dLvl` (target 50 or under), `5 * dLvl` (51–70), or `10 * dLvl` (71+). Light resistance rank then scales it (`<= -3` ×1.5, `<= -2` ×1.4, `<= -1` ×1.2, above 0 ÷2). Add `CHARM_CHANCE` and CHR difference. Clamp 0–95. `bot_bst.cpp` uses that same roll for the log and for whether the mob is worth charming. The server still rolls the attempt.
- Duration is `getCharmDuration` in the same file (base `floor(1.25 * CHR + 150)`, then the dLvl quintic, then `CHARM_TIME`). `battleutils.cpp` `applyCharm` stores the end on `PPet->charmTime`. The bot Leaves when that time is inside 20 seconds, or the pet's HP is under 15. It does not recompute the duration.
- NMs, event, fished, and battlefield mobs are not charmable: `src/map/utils/mobutils.cpp` sets `MobMod::Charmable` to 0 when `m_Type` has those bits. Dynamis does the same in `src/map/utils/zoneutils.cpp`.
- A link group is family plus `m_Link`, or the same `MobMod::Sublink`, inside `MobMod::LinkRadius` (default 10 in `mobutils.cpp`). `src/map/entities/mob_entity.cpp` `CanLink` is that radius check. The bot does not charm a linker that has a partner when a real player is inside that radius.
- A jug is ammo with skill 0 and subskill `>= PETID_SHEEP_FAMILIAR` (21). `getValidJugPetID` in `beastmaster.lua`. Pet names are the ids in `src/map/utils/petutils.h`. `useCallBeast` removes one ammo. Call Beast is ability 85, Charm 52, Fight 69, Leave 71, Sic 72, Reward 78, Ready 251 (`src/map/ability.h`). Sic is sent at the beastmaster. Ready is only a menu, so a jug is sent one pet skill it knows, from Foot Kick (672) through Pentapeck (767), also at the beastmaster.
- Reward accepts pet food 17016–17023 in the ammo slot (`checkReward`). Required levels in `sql/item_equipment.sql`: alpha 12, beta 24, gamma 36, delta 48, epsilon 60, zeta 72, eta 84, theta 96. Eta and theta are above the level 75 cap, so they are not bought. Jugs there: carrot broth 23 (17860), herbal broth 23 (17864), bug broth 33 (17862), carrion broth 33 (17866). Nothing is granted. `shopSells` buys them.
- Vendors in `bot_shops_data.h`, from the NPC scripts: Quesse (Windurst Woods), Ferdoulemiont (Southern San d'Oria), Generoit (Rabao), Mamerie (Kazham), and Neigepance (Bastok Mines) sell alpha, beta, and those four jugs. Theraisie (Upper Jeuno) sells alpha through theta. Toji Mumosulah (Kazham) sells fish broth and seedbed soil.

Camps use the existing solo tables. The charm band is Decent Challenge through Even Match (BS3). If no camp fits that window, the band falls back to −1 through +2. If that is empty too, solo is not forced, so fishing and cooking can be chosen. `partiesCamping` still keeps it out of a zone a party is using. Once a mob is charmed, the hunt window drops to level −4 through +2 and the camp's name list is dropped, so any easier mob in the zone will do. The bot stays in that zone until the charm ends. One charm miss, or no mob in look range that the formula rates at 50% or better, uses a jug for ten minutes. A mob this bot already owns can be charmed again while it is engaged.

Rest for an unpartied soloer: sit when HP is under the usual rest line, or MP is 30% or under, and stand when both are full. At 25% HP with no pet, engaged on a mob at least 3 levels higher, it disengages and walks to its homepoint.

The unlock rows were already in the job runner (Chocobo's Wounds, Save My Son, Path of the Beastmaster, Brutus in Upper Jeuno). `unlockHasRunner` now treats a pool bot with `bot_pool.card_job = 9` as having that runner while `PLAYER_JOBS` or `FRESH_START` is on. Other locked jobs stay blocked for that bot. With `FRESH_START` and `GOALS`, the unlock goal is no longer "not built yet", and the runner starts when that goal is current.

## Logs

- `bots: <name> charms <mob> (<chance>%)`
- `bots: <name> charm failed on <mob> (<chance>%)`
- `bots: <name> releases <mob>`
- `bots: <name> calls <jug pet>`
- `bots: <name> rewards <pet> (<food>)`
- `bots: <name> solos as BST at <zone>`
- `bots: <name> unlocks BST`
- once an hour, while the switch is on: `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking, fished <n>, cooked <n> in the last hour`

The generic `bots: <name> unlocked Beastmaster` line still prints with the BST line.

## Fishing and Cooking

With `BST_SOLO` on, Cooking replaces Leathercraft for a BST main and for a pool bot whose card is BST before the unlock. The craft trip, the guild walk, and supply buying are the ones already used for other crafts. Ingredients come from a vendor, gathering, or fishing. Nothing is granted.

Among recipes in the current Cooking skill band, the pick prefers pet food (17016–17023), then other food the bot can use, then a recipe whose ingredients include a fish the fishing guide says this fishing skill can catch (`craftguide::kFish`), then a result a vendor buys (`item_basic.BaseSell`). A catchable fish ranks above the others in that same group, so the catch is cooked before it is sold. Skill-up still wins inside one of those groups. A supply buy uses the same order. For Cooking, a crystal is not a shelf item, and a fish the shop does not sell is caught, so neither of those blocks the buy of the rest. A recipe whose crystal is already in the bag, and one the vendors cover, comes ahead of one that is waiting on a fish and ahead of pet food whose meat is not sold. A fish the shop does not sell is caught on the fishing trip.

Fishing uses the existing rod, bait, and area trips. Its activity weight sits well above a normal bot's (28 casual, 20 regular, 12 hardcore, plus a little more when the bag has room). Cooking is 24, 18, and 12 on those same styles, and higher while an in-band recipe is already in the bag, still under solo. A hardcore level goal no longer zeroes either of them. Solo stays the larger share. If `map.FISHING_ENABLE` is off, or the bot is under `map.FISHING_MIN_LEVEL`, the fish weight stays 0. A fish stack a vendor buys, past what an in-band recipe still needs, is sold with the other loot once the bag is nearly full. Rods and bait stay. The bag purge does not delete fish, and it does not delete a crystal or ingredient of the bot's craft.

The hourly line is `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking, fished <n>, cooked <n> in the last hour`. The two middle counts are who is on a trip at the census tick. `fished` and `cooked` are how many of those bots were on one at any tick of that hour. The fish and cook weights apply to every BST main and every card-job BST, including under 30, so the counts use that set, and a trip still counts when the bot is not free. Online stays the level-30 soloers. Fish and synth lines are the existing ones: `goes fishing at`, `fishes <zone> for`, `goes crafting (cooking)`.

## Test on the server that already has the BST bots

Set `bots.BST_SOLO` true in that server's settings. Do not edit `settings/bots.lua` in this repo. Leave the client closed. About 16 of the pool bots are already BST at their pool level, so they solo without a fresh start.

Watch the map log. Within a few minutes an unpartied one should print `solos as BST at <zone>`, then `charms`, `charm failed on`, or `calls`. The census line is hourly. `unlocks BST` needs `PLAYER_JOBS` or `FRESH_START` and a pool bot whose card is BST and whose BST job bit is still unset. The bots that are already BST will not print it.

`JOB_BS_TEST.json` watches those lines, plus a fishing trip and a Cooking synth. The solo line stops the run on failure. Charm, the census, the unlock, the fishing trip, and the synth are allowed to time out: charm waits on the walk to camp, the census is an hour, the unlock needs a locked card, and fishing and Cooking wait on the gap between solo sessions.

## Review fixes

- Sic and Ready (`bot_combat.cpp`): fixed. Sic is sent at the beastmaster. A jug is sent a pet skill it knows, from Foot Kick through Pentapeck, at the beastmaster, once that pet is engaged and has 1000 TP.
- Leave on an idle charm (`bot_bst.cpp`): fixed. Leave is used first when the pet is not engaged, and the bot then steps away from a tough freed mob.
- Reward recast (`bot_bst.cpp`): fixed. Reward on recast returns false so the tick can still fight. A food shop trip does not start while the bot or the pet is engaged.
- One charm miss starts jug mode (`bot_bst.cpp`): fixed. A mob this bot owns skips the engaged and claimed checks, so it can be charmed again. While Charm is on recast the bot does not melee.
- Charm rarely counts as safe (`bot_bst.cpp`): fixed in BS3. The target is Decent Challenge or Even Match, and the chance line is 50.
- Freed tough pet (`bot_bst.cpp`): fixed. That path charms without the claim checks. Otherwise it calls a jug already held, or fights. It does not walk off or shop.
- "charm" while a jug is out (`bot_bst.cpp`): fixed. Leave goes on the jug first. The charm is the next tick, once the jug is gone.
- Fish sold under an auction claim (`bot_shop.cpp`): fixed. Auction and bazaar claims are kept before a beastmaster's extra fish is sold to an NPC.
- Charmed hunt still uses the camp's names (`bot_ai.cpp`): fixed. With a charmed pet out, any mob in the easy band is a target, and the bot stays in the zone.
- Jug not put back after Reward (`bot_bst.cpp`): fixed. The ammo id from before the food swap is stored and equipped again.
- No camp, but Solo stays picked (`bot_ai.cpp`): fixed. With no Decent Challenge through Even Match camp the band is −1..+2. If that is empty too, solo weight stays 0 and fishing or cooking can be chosen.

## BS3

Soak had charm landing about one try in four, no Cooking synths, and a census that said 0 fishing while the fish lines were there.

Charm. `getCharmChance` in `scripts/globals/job_utils/beastmaster.lua` is the roll (includeMods true). `charutils::CheckMob` is the difficulty, from `scripts/data/experience_table.lua` and `scripts/globals/exp_difficulty_curve.lua`. 160 is Decent Challenge, 200 is Even Match, 220 is Tough, and one level up is 220 in every bracket through 75. The camp band is `bstCharmBand`: Even Match down through the last Decent Challenge row (−2, then −3 at 31, −4 at 41, −5 at 51, −6 at 61, −7 at 71). A try needs that difficulty and a computed chance of 50 or more (Gauge's "might"). `pickCharm` takes the highest chance inside 30 yalms. One miss, or nothing in that look, sets jug mode for ten minutes. A link next to a real player backs off instead of calling a jug. Both result lines carry the percent: `charms <mob> (<chance>%)` and `charm failed on <mob> (<chance>%)`.

Owned charm gear only. `sql/item_mods.sql` mod 391 (`CHARM_CHANCE`) is on the staves: Light Staff 17557 (+10, level 51), Apollo's Staff 17558 (+15), Iridal Staff 18632 (+10), Chatoyant Staff 18633 (+15). Nothing is bought. If one is already in a bag and the level can wear it, it is equipped for the attempt and the axe comes back after the result. Under 51 there is no such piece.

Cooking. No vendor sells a crystal. `tools/build_shops.py` and `scripts/globals/shop.lua` (`generalGuildStock` COOKING, the regional tables) stock ingredients, not fire through dark. The old buy required every piece, including the crystal, to be on a shelf, so every recipe was rejected and `goes crafting (cooking)` never printed. A crystal no longer fails the buy, and it is not put on the shopping list. An ingredient has to be held, sold, or a fish this fishing skill can catch. Hare meat (4358) is not sold, so Pet Food Alpha does not win while roasted corn (70005, millioncorn 629), a hard-boiled egg, or orange juice can be bought. A recipe whose crystal is already held beats one that is waiting on a fish. The bag purge keeps a Cooking crystal or ingredient. Other crafts are deleted again when the bag is nearly full. When the recipe can be made, craft weight rises and stays under solo. The guild is still Piketo-Puketo in Windurst Waters. A BST with gil buys the sold pieces, keeps the crystal that drops while it solos, and synths.

Census. The snapshot counts a fishing trip and a Cooking craft trip at the census tick, including a pause between casts and the walk to the guild. The bots counted are the ones the fish and cook weights apply to: BST mains and card-job BSTs, including under 30, and a trip still counts when the bot is not free. Online stays the level-30 soloers. `fished` and `cooked` are distinct bots seen in that state on any think during the hour. The line is `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking, fished <n>, cooked <n> in the last hour`.

Test on the server that already has the bots. Set `bots.BST_SOLO` true there. Do not edit `settings/bots.lua` in this repo. Leave the client closed. Watch a percent on both charm lines, a `calls` after a miss or when no Decent Challenge or Even Match is in look range, `goes crafting (cooking)` once the bot has gil and a matching crystal, and the census line with the hour counts. `map.FISHING_ENABLE` stays on.

## Review fixes

- Nearly full bags (`bot_gear.cpp`): fixed. The purge keeps a crystal or craft ingredient only when Cooking is this bot's craft. Other jobs delete those stacks again once free slots drop below the spare line.
- Census still 0 fishing (`bot_bst.cpp`): fixed. `bot.fishing` was already the trip test. The fish lines come from BST mains under 30 and from card-job BSTs, which `bstSoloer` skips, and a trip can continue when the bot is not free, which never reached the census. Fishing and cooking now count that same weight set, including a trip that is not on a free bot. Online stays the level-30 soloers.
- Charm staff left on (`bot_bst.cpp`): fixed. Charm gear is not equipped while `PLAYER_ITEMS` is off, because nothing would swap it back. Leaving the attempt, or starting jug mode, clears the hold and sets `wearCheck` so the axe comes back.
- Party "charm" walks off (`bot_bst.cpp`): fixed. In a party the only target is the party's mob. `pickCharm` runs only while unpartied.
- Attacked Even Match stops the fight (`bot_bst.cpp`): fixed. When Charm is on recast, or HP is at the too-weak line, that path fights instead of disengaging and standing idle.
- Crystal skipped for every craft (`bot_trade.cpp`): fixed. The missing-crystal and unsold-fish skip in `craftToBuy` is limited to Cooking.
- Cook weight above solo (`bot_ai.cpp`): fixed. The ready boost stays under solo when solo is set. A supply-skipped recipe is not ready. A rare result already held was already rejected by `canMake`.
- `cookingNow` dead terms (`bot_bst.cpp`): fixed. For those BST cooks, Craft activity and a synth in progress count even when the trip object is not set yet.
- Camp band comment (`bot_ai.cpp`): fixed. The comment names Decent Challenge through Even Match, and the charmed hunt at level −4 through +2.
