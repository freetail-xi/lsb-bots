# Job NM notes

Natural magic, Job C. `NATURAL_MAGIC` defaults off. `FRESH_START` forces it on. With both off, prepare still caps skills, grants spells, sets blue magic, and grants Corsair rolls. The want list does not look for scrolls.

`settings/bots.lua` was not edited. Only `settings/bots.lua.example`.

## Switch

`bots.h:258-261` `naturalMagicOn()` is `freshStartOn()` or `settingOr("bots.NATURAL_MAGIC", false)`. A missing key is off.

`settings/bots.lua.example:32-36` documents the key and sets `NATURAL_MAGIC = false`. The `FRESH_START` comment at `:27` says that switch forces this one on.

## Switch off

`FRESH_START` off and `NATURAL_MAGIC` off:

- `bot_gear.cpp:1163-1167` still calls `learnSpells` and `setBlueMagic`.
- `bot_gear.cpp:1216-1218` still adds `capAllSkills`.
- `bot_gear.cpp:1220-1222` still adds `setNewPlayer(false)` when `FRESH_START` is off. That line is unchanged.
- `bot_gear.cpp:1237` still grants Corsair rolls.
- `bot_ai.cpp:11066` calls `considerWants` only when `PLAYER_ITEMS` is on, the same as before. `readScroll` (`bot_ai.cpp:8272`) returns immediately.

## Switch on

`prepare` (`bot_gear.cpp:1132`) skips the grants:

- No `learnSpells`, no `setBlueMagic` (`bot_gear.cpp:1163-1167`).
- No `capAllSkills` (`bot_gear.cpp:1216-1218`). Skills move only when the server's `TrySkillUP` lands a skill-up.
- No Corsair roll `addLearnedAbility` (`bot_gear.cpp:1237`).
- `setNewPlayer(false)` still runs unless `FRESH_START` is also on (`bot_gear.cpp:1220-1222`). `FRESH_START` is what leaves the new-player flag.

A real skill-up already tells the client. `capAllSkills` pushes `GP_SERV_COMMAND_CLISTATUS2` (`src/map/lua/lua_base_entity.cpp:11171-11172`). `TrySkillUP` pushes that same packet when the shown skill rises by a point (`src/map/utils/charutils.cpp:3946-3962`), plus the skill-up message. Tenths of a point do not push until the displayed skill changes, which is how a player client works. Nothing in the bot module filters that packet (`CCharEntity::isPacketFiltered` does not drop it). No second send was added.

## Scrolls

A spell the main job or the sub job can cast at its current level, that the bot does not know, becomes one scroll want. Trusts, blue magic, and merit or addendum spells are not on the list (`bot_ai.cpp:7822-7824`, `7850-7852`). The scroll item is the one whose name is `scroll_of_<spell>`, or the hyphen form, a schema, a pact, or a geomancy plate (`bot_ai.cpp:7781-7786`). An exclusive (EX) item is not used.

`considerWants` (`bot_ai.cpp:8415`) runs the scroll look when `NATURAL_MAGIC` is on, including when `PLAYER_ITEMS` is off (`bot_ai.cpp:8448-8451`). With `PLAYER_ITEMS` on, a gear, ammo, or medicine trip still starts first (`bot_ai.cpp:8559`). The look is still only while the bot is unpartied, not a citizen, not in a fight, and idle (`bot_ai.cpp:8419-8430`), and at most every five minutes (`bot_ai.cpp:8432-8436`).

Order (`bot_ai.cpp:8197-8218`, `scrollTier` at `7875-7922`):

1. A scroll the bot can buy now from the vendor the shop trip would walk to, or a drop-only scroll a mob in the farm window drops. A buy beats a drop at the same tier.
2. Among those, the job's own spells, then any cure, enfeeble, or nuke, then the rest. White mage and scholar: cures. Red mage: enfeebles. Black mage: elemental nukes. Bard, summoner, geomancer, ninja: that job's spell group. Paladin and rune fencer: cures and divine magic.
3. Then the price at that vendor. The price has to fit `shopGilBudget` (`bot_shop.cpp:772`, the same `SHOP_GIL_RESERVE` and `SHOP_GIL_SHARE` as other buys, `bot_shop.cpp:88-98`). A scroll whose nearest open vendor costs more than the budget is not a buy, even when a farther shelf is cheaper (`bot_ai.cpp:8171-8174`).
4. If that trip does not start, the next scroll is tried (`bot_ai.cpp:8238-8251`). If nothing can be bought or farmed yet, the best vendor scroll is remembered and the bot waits. It is not a "no source" line.

The buy vendor is the open shelf `shopForSupplies` would pick (`bot_shop.cpp:826` `supplyShelf`): nearest, then cheaper. The remembered wait still names the cheapest shelf (`bot_shop.cpp:777` `cheapestShelf`). The walk and the buy packet are the existing shop trip (`takeItem` into `shopForSupplies`). A drop-only scroll uses the existing farm trip. A scroll with no vendor and no mob in the farm window waits. Once the spell is known, the want, the farm item, and the farm goal for that scroll are cleared (`bot_ai.cpp:7993` `releaseScrollFarm`).

Once the scroll is in the bag, `readScroll` (`bot_ai.cpp:8272`) sends the same item-use packet as a player (`bot_ai.cpp:8400`, `useItem` at `6896`). The bot stands while that item state is running. A fight, or the state ending, lets go. A scroll the server refuses is skipped for five minutes and the next scroll in the bag is tried. A mission, hourglass, or order walk is left alone (`bot_ai.cpp:8317-8318`). The learn log is written when `hasSpell` becomes true, which is the scroll script's `addSpell`, not a direct `charutils::addSpell` from the bot.

## Log lines

- `bots: <name> wants scroll <spell> (<vendor zone>)` — `bot_ai.cpp:7934`. Once per spell per hour. A buy logs it when the shop trip starts, and the zone is that trip's (`bot_ai.cpp:8256`). A scroll the bot is only saving for still names the cheapest shelf. A drop farm does not use this line.
- `bots: <name> learns <spell>` — `bot_ai.cpp:8285`. After the scroll use has taught it. Names are the spell name with spaces, so Cure II is `Cure II`.
- `bots: <name> blue magic waits on a mob` — `bot_gear.cpp:1173`. Once per job, at prepare, while the main job is blue mage.

The shop trip still logs the existing `goes shopping` line when the walk starts.

## Blue magic

Not built. `setBlueMagic` does not run. Blue spells are left out of the scroll book. A blue mage logs the wait line and does not buy blue magic. Subjob spells that come on scrolls are still wanted.

## Other gaps

- Corsair rolls are not granted. On this server a player learns a roll from that job's die (`scripts/items/warrior_die.lua` and the other `*_die.lua`). Buying dice is not in this job.
- A spell with no scroll item (Ifrit and the other avatar spells, quest spells) waits. There is no grant.
- A party, a citizen, or a bot that is not idle does not shop for a scroll. A scroll already in the bag is read on a free tick, including after a shop trip returns (`bot_ai.cpp:11060` and `:11121`), and not during a mission, hourglass, or order walk.
- `SHOP_GIL_RESERVE` is not forced to 0 here. That override is the small-purse job. Under the example reserve of 1000, a bot needs more than 1000 gil before Cure (67 or 68) fits the budget.
- This tree cannot compile, and the client was not launched.

## How to test alone

`FRESH_START` off, `NATURAL_MAGIC` on, `PLAYER_ITEMS` off so the first idle tick is the scroll and not a gear trip. One white mage at level 5 or higher, no Cure in `char_spells`, no party, not a citizen. Gil above `SHOP_GIL_RESERVE` plus the scroll (Cure is 67 at Kususu in Port Windurst and 68 at Sororo in Bastok Markets). `BOT_PARTIES` off, or the bot under `SOLO_BELOW`, and idle (activity none): the first tick after login, or the gap after a solo activity ends.

Expect `goes shopping`, then `wants scroll Cure (<that shop's zone>)`, then `learns Cure`. `char_spells` stays empty until that use. Weapon skill stays 0 until hits land. There is no `capAllSkills` in that bot's prepare script.

With both switches off, a prepare still caps skills and fills spells, and the scroll lines do not appear.

A blue mage with the flag on logs `blue magic waits on a mob` at prepare and gains no blue spells.

## Review fixes

- `bot_ai.cpp` learned scroll keeps farming (important): fixed. When the spell is known, `releaseScrollFarm` clears `wantItem`, `wantedItem`, `farmItem`, and `farmGoal` for that scroll and stops a farm that was collecting it.
- `bot_ai.cpp` stuck on one unaffordable scroll (important): fixed. A buy is priced at the open vendor `shopForSupplies` walks to (`supplyShelf`). If `takeItem` does not start, the next scroll is tried.
- `bot_ai.cpp` one unreadable scroll blocks the bag (important): fixed. A refused scroll, or one `spell::CanUseSpell` rejects, is skipped for five minutes and the next scroll in the bag is read. A locked item is passed over.
- `bot_ai.cpp` scroll read ignores an attack (nit): fixed. The bot stands only while `CItemState` is current. Engaged, claimed, or attacked clears `learnSpell` and lets `think` continue.
- `bot_ai.cpp` wants-scroll zone (nit): fixed. A buy logs the line after the trip starts and names `bot.shop`'s zone.
- `bot_ai.cpp` readScroll interrupts a mission walk (nit): fixed. It returns without reading while `mission`, `hourglass`, or `order` is set.
- `bots.h` `learnItem` unread (nit): fixed. It is the scroll being read: the farm clear uses it, and a refused use skips that item.
