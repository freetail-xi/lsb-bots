# Job SP notes

Small purse, Job J. `SMALL_PURSE` defaults off. `FRESH_START` forces it on (`bots.h:579-581`). With the switch off, `SHOP_GIL_SHARE` and `SHOP_GIL_RESERVE` are unchanged, no early buy runs, and the new log line is not written.

## What changed

**`bots.h:572-581` `shopGilFloor`, `smallPurseOn`.** The floor setting is `bots.SHOP_GIL_FLOOR`, default 10. The switch is on when `bots.SMALL_PURSE` is true or `FRESH_START` is on.

**`settings/bots.lua.example:82-87`.** `SMALL_PURSE = false` and `SHOP_GIL_FLOOR = 10`. The `FRESH_START` comment at line 25 lists the switch. `settings/bots.lua` was not edited.

**`bot_shop.cpp` `budgetOf`, `earlySpend`, `spendCap`.** With the switch on, the reserve used for ordinary shopping is 0, whatever `SHOP_GIL_RESERVE` says. A purse under 1000 (`kOldReserve`) may spend `gil - SHOP_GIL_FLOOR` on the early buy, so 30 percent of 80 gil (24) is not the cap on that buy. At 1000 or above, the early buy uses the share, still with the reserve at 0. Ordinary shopping keeps the share. When that share is smaller than the floor (the gil left after the early buy), a fishing trip may spend up to the floor, which is enough for one lugworm (9 gil). A craft restock does not.

**`bot_shop.cpp:1407` `shopSmallPurse`.** One buy, in this order, then it stops:

1. A weapon, if the main hand is empty and the bag does not already hold one this job can wear (`bot_shop.cpp:1280`). MNK and PUP are not empty. The piece is `shopCheapWeapon` with the job's weapon skills (`bot_gear.cpp:2283`).
2. Cure, if this job can cast it at the current level and does not already know it or hold the scroll. Otherwise the job's first spell: lowest level it can cast now, then lowest spell id, among scrolls the shop table sells (`bot_shop.cpp:1328-1369`). The scroll id is the spell id plus 4608 (`bot_shop.cpp:70`). Cure is 4609. Trusts and blue magic are skipped. A second spell is not bought. If that scroll exists and this purse cannot pay for it yet, armour does not spend the gil (`bot_shop.cpp:1469`).
3. One cheapest piece for an empty armour slot (`bot_shop.cpp:1382`), and only while the purse is under 1000.

A party buys only from a vendor in the city it is already idle in (`bot_ai.cpp:10201`). A bot with no party may walk to the vendor (`bot_ai.cpp:11487`). The trip is the existing shop walk. Nothing is granted: the buy packet is the same one a player sends. The scroll is not used, so the spell is not learned here. Holding the scroll, or already knowing the spell, stops a second buy.

**`bot_shop.cpp:708-712`.** After the gil actually leaves, and only for this buy:

`bots: <name> spends <gil> of <purse> on <item> (small purse)`

`<purse>` is the gil they held at that moment. `<item>` is the pretty name (`scroll of cure`). The older shop line (`buys 1 scroll of cure from ... for 67g`) is still written.

**`bot_gear.cpp:2393`.** While that scroll is still the buy, the cheap-armour pass in `holdForWeapon` does not run ahead of it.

## Floor

`SHOP_GIL_FLOOR` is the gil the early buy will not spend. Default 10. One lugworm is 9, so a fisher can still buy one bait from what is left. A home point warp inside the same group costs 0. A warp to another group is 500 gil (`500 * fee`). The default is a few gil toward that, not the fare. Raise `SHOP_GIL_FLOOR` to hold a fare back. An 80 gil purse with a floor above 13 cannot also pay 67 for Cure. The floor is ignored while the switch is off.

## Assumptions

- A level 1 White Mage can cast Cure. Red Mage learns it at 3, Paladin and Scholar at 5. A level 1 Black Mage's first spell is Stone (scroll 4767, 67 or 68 gil). A job with no spell it can cast yet skips the scroll.
- Cure is 67 gil at Kususu and Regine, and 68 at Sororo. The nearer open vendor wins. Both prices fit in 80 minus the default floor (70).
- `charCreate` puts a weapon in the main hand, so the 80 gil test buys the scroll, not a weapon. An empty main hand buys the weapon first.
- `prepare` still grants every spell while `FRESH_START` is off. A bot who already knows Cure, or already holds the scroll, does not buy it. `FRESH_START` skips that grant. This job does not call `addSpell`.
- The shop walk still uses the existing `travel()` when the vendor is in another zone.
- No auction house, and no item is created except by the shop packet.

## How to test alone

Rebuild and restart the map. One bot, not in a party, not a citizen, already in the city that sells the scroll. Stand in that zone: a city with no real player stands the bot idle before the buy, unless `ACTIVE_EVERYWHERE` is on. `SHOPPING` can stay off. `GOALS` off, so the planner does not send them out first. Set gil on inventory slot 0.

1. `SMALL_PURSE` false, `FRESH_START` false, `SHOP_GIL_RESERVE` 1000. White Mage, a weapon already in the main hand, Cure not in `char_spells`, scroll 4609 not in the bag, 80 gil. They buy nothing. The log has no `small purse` line.
2. Set `SMALL_PURSE` true and restart. The same bot walks to the scroll vendor. The log shows `bots: <name> spends 67 of 80 on scroll of cure (small purse)` in Windurst or San d'Oria, or `spends 68 of 80` in Bastok. They do not buy a second scroll. Gil left is 13 or 12, which is still at least `SHOP_GIL_FLOOR`. No armour buy follows: what is left cannot pay for a piece and keep the floor.
3. Set `SMALL_PURSE` false again, put the gil back to 80, and remove the scroll. They buy nothing, the same as step 1.
4. `SMALL_PURSE` true, empty main hand and no wearable weapon in the bag, 80 gil. The log names a weapon, not the scroll. After that weapon is in the bag, the next buy is the scroll.
5. `FRESH_START` true and `SMALL_PURSE` left false. The early buy still runs, because fresh start forces the switch on.

## Review fixes

- `bot_gear.cpp` armour ahead of an unaffordable scroll: fixed. `scrollHoldsArmour` steps aside when a poor purse still has a scroll at any price (`earlyScroll` with an unlimited budget), not only when `earlySpend` can pay now.
- `bot_shop.cpp` unarmed bot spends the weapon gil: fixed. If no weapon fits the budget but `smallPurseWeaponAny` finds one, the early buy waits a minute instead of buying a scroll or armour. In a party that search is this zone only, so a weapon sold only in another nation does not block a scroll here.
- `bot_shop.cpp` failed trip starts again next tick: fixed. `releaseShop` sets `earlyBuyAt` five minutes out when an early-buy trip ends with nothing spent (shelf price above the budget, item missing, stuck walk, shop cap, or the trip dropped).
- `bot_shop.cpp` scroll bought again after a sell: fixed. While `SMALL_PURSE` is on, `keptScroll` makes `keepItem`, the bag purge, and the bazaar list hold an unlearned spell scroll until it is used. This job does not call `addSpell`. Job NM reads the scroll after the merge. Holding it already stops a second buy.
- `bot_shop.cpp` party buys past a local weapon: fixed. `shopCheapWeapon` takes `hereOnly`, and the early buy passes it for a party, so the weapon is one sold in the current zone.
- `bot_ai.cpp` armed party never buys, and a trip starts under an invite: fixed. The small-purse branch is outside the unarmed gate. Invite and join are tested before `shopSmallPurse`. A trip already walking is continued by `onShopTrip`.
- `bot_shop.cpp` "(small purse)" on a purse of 1000 or more: fixed. `trip.smallPurse` is set only when `(early || ownGil) &&` the purse is under 1000.
- `bot_gear.cpp` spell scan every tick: fixed. `scrollHoldsArmour` caches the hold on the bot for a minute, keyed by job and level.
- `bot_shop.cpp` floor spent on crystals: fixed. `budgetOf` no longer raises the slice to the floor. `shopForFishing` does, so one lugworm still fits and a craft restock keeps the share.
