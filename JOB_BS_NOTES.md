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

Camps use the existing solo tables. A solo beastmaster's window is mobs from its level +2 through +7, and a camp may start above the bot. If no camp fits that window, the band falls back to −1 through +2. If that is empty too, solo is not forced, so fishing and cooking can be chosen. `partiesCamping` still keeps it out of a zone a party is using. Once a mob is charmed, the hunt window drops to level −4 through +2 and the camp's name list is dropped, so any easier mob in the zone will do. The bot stays in that zone until the charm ends. Three charm misses, or a mob that is not a safe charm, uses a jug for ten minutes. A mob this bot already owns can be charmed again while it is engaged. Charm is worth trying from about 35% up.

Rest for an unpartied soloer: sit when HP is under the usual rest line, or MP is 30% or under, and stand when both are full. At 25% HP with no pet, engaged on a mob at least 3 levels higher, it disengages and walks to its homepoint.

The unlock rows were already in the job runner (Chocobo's Wounds, Save My Son, Path of the Beastmaster, Brutus in Upper Jeuno). `unlockHasRunner` now treats a pool bot with `bot_pool.card_job = 9` as having that runner while `PLAYER_JOBS` or `FRESH_START` is on. Other locked jobs stay blocked for that bot. With `FRESH_START` and `GOALS`, the unlock goal is no longer "not built yet", and the runner starts when that goal is current.

## Logs

- `bots: <name> charms <mob> (<chance>%)`
- `bots: <name> charm failed on <mob>`
- `bots: <name> releases <mob>`
- `bots: <name> calls <jug pet>`
- `bots: <name> rewards <pet> (<food>)`
- `bots: <name> solos as BST at <zone>`
- `bots: <name> unlocks BST`
- once an hour, while the switch is on: `bots: bst soloers: <n> online, <n> with a pet`

The generic `bots: <name> unlocked Beastmaster` line still prints with the BST line.

## Fishing and Cooking

With `BST_SOLO` on, Cooking replaces Leathercraft for a BST main and for a pool bot whose card is BST before the unlock. The craft trip, the guild walk, and supply buying are the ones already used for other crafts. Ingredients come from a vendor, gathering, or fishing. Nothing is granted.

Among recipes in the current Cooking skill band, the pick prefers pet food (17016–17023), then other food the bot can use, then a recipe whose ingredients include a fish the fishing guide says this fishing skill can catch (`craftguide::kFish`), then a result a vendor buys (`item_basic.BaseSell`). A catchable fish ranks above the others in that same group, so the catch is cooked before it is sold. Skill-up still wins inside one of those groups. A supply buy uses the same order, and only when a shop sells every missing piece. A fish the shop does not sell is caught on the fishing trip.

Fishing uses the existing rod, bait, and area trips. Its activity weight sits well above a normal bot's (28 casual, 20 regular, 12 hardcore, plus a little more when the bag has room). Cooking is 20, 14, and 8 on those same styles. A hardcore level goal no longer zeroes either of them. Solo stays the larger share. If `map.FISHING_ENABLE` is off, or the bot is under `map.FISHING_MIN_LEVEL`, the fish weight stays 0. A fish stack a vendor buys, past what an in-band recipe still needs, is sold with the other loot once the bag is nearly full. Rods and bait stay. The bag purge still does not delete fish.

The hourly line is `bots: bst soloers: <n> online, <n> with a pet, <n> fishing, <n> cooking`. Fish and synth lines are the existing ones: `goes fishing at`, `fishes <zone> for`, `goes crafting (cooking)`.

## Test on the server that already has the BST bots

Set `bots.BST_SOLO` true in that server's settings. Do not edit `settings/bots.lua` in this repo. Leave the client closed. About 16 of the pool bots are already BST at their pool level, so they solo without a fresh start.

Watch the map log. Within a few minutes an unpartied one should print `solos as BST at <zone>`, then `charms`, `charm failed on`, or `calls`. The census line is hourly. `unlocks BST` needs `PLAYER_JOBS` or `FRESH_START` and a pool bot whose card is BST and whose BST job bit is still unset. The bots that are already BST will not print it.

`JOB_BS_TEST.json` watches those lines, plus a fishing trip and a Cooking synth. The solo line stops the run on failure. Charm, the census, the unlock, the fishing trip, and the synth are allowed to time out: charm waits on the walk to camp, the census is an hour, the unlock needs a locked card, and fishing and Cooking wait on the gap between solo sessions.

## Review fixes

- Sic and Ready (`bot_combat.cpp`): fixed. Sic is sent at the beastmaster. A jug is sent a pet skill it knows, from Foot Kick through Pentapeck, at the beastmaster, once that pet is engaged and has 1000 TP.
- Leave on an idle charm (`bot_bst.cpp`): fixed. Leave is used first when the pet is not engaged, and the bot then steps away from a tough freed mob.
- Reward recast (`bot_bst.cpp`): fixed. Reward on recast returns false so the tick can still fight. A food shop trip does not start while the bot or the pet is engaged.
- One charm miss starts jug mode (`bot_bst.cpp`): fixed. A mob this bot owns skips the engaged and claimed checks, so it can be charmed again. While Charm is on recast the bot does not melee.
- Charm rarely counts as safe (`bot_bst.cpp`): fixed. The safe line is 35, so a +3 at about 41% is worth a charm.
- Freed tough pet (`bot_bst.cpp`): fixed. That path charms without the claim checks. Otherwise it calls a jug already held, or fights. It does not walk off or shop.
- "charm" while a jug is out (`bot_bst.cpp`): fixed. Leave goes on the jug first. The charm is the next tick, once the jug is gone.
- Fish sold under an auction claim (`bot_shop.cpp`): fixed. Auction and bazaar claims are kept before a beastmaster's extra fish is sold to an NPC.
- Charmed hunt still uses the camp's names (`bot_ai.cpp`): fixed. With a charmed pet out, any mob in the easy band is a target, and the bot stays in the zone.
- Jug not put back after Reward (`bot_bst.cpp`): fixed. The ammo id from before the food swap is stored and equipped again.
- No camp, but Solo stays picked (`bot_ai.cpp`): fixed. With no +2..+7 camp the band is −1..+2. If that is empty too, solo weight stays 0 and fishing or cooking can be chosen.
