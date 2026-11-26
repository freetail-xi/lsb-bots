# Job EG: endgame farm teams and Jeuno bazaars (2026-11-26)

Design only. No code in this folder or in `..\freetail-server` was changed.

This module already runs level-capped parties, camps, job changes, fishing, crafting, gathering, and paced logouts. The owner's goal is a few level-75 parties that farm things real players buy, then stand in Jeuno and sell them from bazaars. Crafters, fishers, and gatherers use the same bazaar rules for what they make. Dynamis, Einherjar, Sea, and Sky with players come later; this job does not send bots into those instances.

Bots are in-process characters. They already act by building a client packet and handing it to `packets.dispatch` (`bot_ai.cpp` `send`, around 4076). Fishing (`bot_trade.cpp` `sendFish`, 0x110) and synth (`sendSynth`, the combine-ask packet) go through that path. The bazaar packets below are registered the same way (`packet_system.cpp` 142-147 and 352-354), so a bot can open, price, and show a bazaar without a new server command. What the module cannot do yet is listed in section 3.

Server facts are cited as `file:line` under `..\freetail-server` unless the path starts in this folder. Anything not confirmed in those files is marked as an assumption.

## 1. Bazaars on this server

A bazaar is not a separate shop. It is inventory slots with a price, plus a flag on the character. Only `LOC_INVENTORY` is listed (`0x10a_bazaar_itemset.cpp` 42 and 85, `location = 0`). Mog safe, satchel, and the other bags are not for sale.

### Packets

Seller, in this order:

| Packet | Id | What the client is doing | What the server does |
| --- | --- | --- | --- |
| `GP_CLI_COMMAND_BAZAAR_CLOSE` | 0x10B | Opens the Set Prices menu (`0x10b_bazaar_close.h` 26-28) | `AllListClearFlg` must be 0 (`0x10b_bazaar_close.cpp` 33). Kicks anyone browsing, sets `isSettingBazaarPrices`, and refreshes the character (`36-57`). The bazaar icon hides while this is set (`char_entity.cpp` `hasBazaar` 910-916). |
| `GP_CLI_COMMAND_BAZAAR_ITEMSET` | 0x10A | Sets one slot's price (`0x10a_bazaar_itemset.h` 26-30). `ItemIndex` is the inventory slot, `Price` is gil each. | Refused unless `isSettingBazaarPrices` is set (`0x10a_bazaar_itemset.cpp` 36). Price must be 0 through 99,999,999 (`37`). Price 0 takes the item off the list (`68-75`). Writes `char_inventory.bazaar` (`85`). |
| `GP_CLI_COMMAND_BAZAAR_OPEN` | 0x109 | Leaves the price menu with something priced (`0x109_bazaar_open.h` 26) | Clears `isSettingBazaarPrices` and refreshes the character (`0x109_bazaar_open.cpp` 31-37). The icon appears only if some inventory item still has a price. |
| `GP_CLI_COMMAND_INSPECT_MESSAGE` | 0xDE | Sets the bazaar comment (`0x0de_inspect_message.h` 27-29) | Stores up to 120 bytes in `char_stats.bazaar_message` (`0x0de_inspect_message.cpp` 35-45). Does not require the price menu. Blocked in a cutscene (`29-30`). |

Buyer (real players; the farming bots do not need to buy):

| Packet | Id | Role |
| --- | --- | --- |
| `GP_CLI_COMMAND_BAZAAR_LIST` | 0x105 | Asks to browse. `UniqueNo` is the seller's character id, `ActIndex` the target index (`0x105_bazaar_list.h` 26-31). |
| `GP_SERV_COMMAND_BAZAAR_LIST` | 0x105 | One packet per priced slot: item id, quantity, price, tax (`0x105_bazaar_list.cpp` 26-37). |
| `GP_CLI_COMMAND_BAZAAR_BUY` | 0x106 | Buys `BuyNum` of the slot (`0x106_bazaar_buy.h` 26-30). `BuyNum` must be 1-99 (`0x106_bazaar_buy.cpp` 48). |
| `GP_CLI_COMMAND_BAZAAR_EXIT` | 0x104 | Stops browsing (`0x104_bazaar_exit.h` 26). |
| `GP_SERV_COMMAND_BAZAAR_SHOPPING` | 0x108 | Tells the seller someone entered or left (`0x108_bazaar_shopping.h` 36). |
| `GP_SERV_COMMAND_BAZAAR_SALE` | 0x10A | Tells the seller a sale went through (`0x10a_bazaar_sale.h` 30). |
| `GP_SERV_COMMAND_BAZAAR_CLOSE` | 0x107 | Tells browsers the bazaar emptied or the seller reopened prices (`0x107_bazaar_close.h` 29). |

A sale is a server transaction (`bazaar_purchase.cpp`). The buyer pays price times quantity, plus tax. The seller receives the price without tax (`0x106_bazaar_buy.cpp` 108-119, `bazaar_purchase.cpp` 136-144). Tax is `zoneTax * base / 10000` added to the base. `CZone::GetTax` is that scaled value (`zone.cpp` 172-174, 438). The zone schema says tax defaults to 0 and every zone reads 0 today (`data/datasets/zones/settings/yaml.h` 218-219). Lower Jeuno's zone file has no `tax` key (`data/zones/lower_jeuno/zone.yaml`). So in Jeuno the buyer pays the listed price.

The seller's inventory is updated on the character object. A bot does not have to parse the sale packet. It can read the slot afterward. A partial sale leaves the remainder priced (`bazaar_purchase.cpp` 92-99). When the last priced item is gone, the server clears the icon (`0x106_bazaar_buy.cpp` 180-216).

### The icon

`hasBazaar()` is false while the price menu is open or the character is a Monipulator (`char_entity.cpp` 910-916). Otherwise it is true when any inventory item has a non-zero price (`918-930`). That bit is `BazaarFlag` on the character update and the status packet (`char_update.cpp` 320, `char_status.cpp` 297).

A browse only succeeds if the seller `hasBazaar()`, the ids match, and both characters share `m_moghouseID` (`0x105_bazaar_list.cpp` 40-42). Out in the city that id is 0 for everyone, so anyone in the zone can look. Inside a mog house only someone in that same house can look. Sellers stand in the city, not in a mog house.

### What cannot be listed

- Exclusive items are skipped with no error (`0x10a_bazaar_itemset.cpp` 66). The price is not written.
- Currency is refused (`54-57`). Gil sits in slot 0 (`0x106_bazaar_buy.cpp` 97-98), so slot 0 is never a listing.
- A busy item that is not already on the bazaar is refused (`60-63`).
- Cutscenes block every bazaar packet (`BlockedState::InEvent` on each validate). Monstrosity blocks opening the price menu (`0x10b_bazaar_close.cpp` 30-32).

Rare is not checked at listing time. A rare item can be priced. The buyer's receive step rejects a second copy (`transaction.cpp` 180, and the treasure pool does the same at `treasure_pool.cpp` 336). So a rare item sells once, to someone who does not already have it. The brief expected rare to be unsellable. On this server it is sellable, with that limit. No-auction blocks the AH (`auctionutils.cpp` 73 and 152), not the bazaar. No-sale blocks an NPC vendor, not the bazaar.

Beastmen seals are the case that matters. `beastmens_seal` (1126), `kindreds_seal` (1127), `kindreds_crest` (2955), `high_kindreds_crest` (2956), and `sacred_kindreds_crest` (2957) are all exclusive, no-auction, and no-sale (`sql/item_basic.sql` 1122-1123 and 2951-2953). They cannot be bazaared and they cannot go on the AH. They still drop: a non-NM that is not too weak, outside Dynamis and Lumoria, rolls a seal 20% of the time (`mob_entity.cpp` 1186-1201). With Abyssea content enabled, level 70-79 mobs roll Kindred's Seal or Kindred's Crest (`960-962`). The default settings enable Abyssea (`settings/default/main.lua` 35) and set `RESTRICT_CONTENT` to 0 (`25`), and `IsContentEnabled` allows a tag when restriction is off even if the enable flag is off (`luautils.cpp` 2563-2582). Seals are a reason to kill beastmen, and a reason not to try to sell the seal.

### Limits

- Price 0 through 99,999,999 per item (`0x10a_bazaar_itemset.cpp` 37).
- Buy quantity 1-99 (`0x106_bazaar_buy.cpp` 48). One listing is one inventory slot. The price is per piece. Buying 5 from a stack of 12 charges five times the price.
- A character cannot buy from their own bazaar (`78-80`).
- The buyer needs a free inventory slot and enough gil for price plus tax (`78`, `122-129`). Overflow of the total is rejected (`111-116`).
- Inventory starts at 30 (`sql/char_storage.sql` 15, `settings/default/main.lua` `START_INVENTORY` 114) and `AddBuff` clamps the size to 80 (`item_container.cpp` 75-78). The container array allows 120 (`item_container.h` 60) but a character does not get that.
- Gil is a currency stack capped at 999,999,999 (`item_currency.cpp` 28). `earn` fails if the gil does not fit (`transaction.cpp` 591-601, and `setQuantity` clamps to the stack at `item.cpp` 225). A sale that would overflow the seller's gil fails and the item stays. There is no separate "maximum number of bazaar rows" beyond the inventory slots that have a price.
- AH listings, for the later unsold step, are capped at 7 (`settings/default/map.lua` `AH_LIST_LIMIT` 60). The fee is a base plus a percent of the price, clamped to 10,000 gil (`51-55`, `auctionutils.cpp` 160-176 and 196-198).

### Zone and logout

Nothing in the bazaar handlers clears `char_inventory.bazaar` on a zone change or a logout. Prices are loaded with the inventory (`charutils.cpp` `LoadInventory` 1014-1031). A new character object starts with `isSettingBazaarPrices` false (`char_entity.cpp` 263), so a priced item shows the icon again as soon as that character is in a zone.

A buyer can only resolve a seller who is in the zone right now (`0x105_bazaar_list.cpp` 40). Logging out removes the character, so the bazaar disappears until the next login, even though the prices are still in the database. Zoning does not, by itself, wipe the prices. The browse list (`BazaarCustomers`) is in memory only (`char_entity.h` 661). People who had the bazaar open are not a problem after a zone: they are no longer customers of the new zone's copy, and a failed resolve is ignored (`0x104_bazaar_exit.cpp` 37-40).

Paced logout (`bot_module.cpp` `canEndSession`, around 2478) will take a sitter offline and hide the bazaar. A sitter has to be exempt the way a citizen already is (`canEndSession` returns false for `bot.citizen`). Citizens themselves are the wrong sellers: they walk from NPC to NPC (`bot_citizen.cpp` 1-6 and `citizenAct`).

## 2. What is worth farming

Drop rates in the mob files are names, not percents. `always` is 100%, `very_common` 24%, `common` 15%, `uncommon` 10%, `rare` 5%, `very_rare` 1% (`data/enums/drop_rate.yaml` 6-15). "Rare" there is how often it drops. The Rare item flag is a different thing (`data/enums/item_flag.yaml` 29-30).

A level-75 party, under today's puller, fights about level 72-80 (section 3). The camp table only sends that party to rows whose band includes 75. Those rows are Mount Zhayolm, Aydeewa Subterrane, and Halvung, all 66-75, and Lufaise Meadows, 74-83 (`bot_camps_data.h` 54-57). Lufaise's Tavnazian Rams are 82-84 (`lufaise_meadows/mobs.yaml` 2893-2896), which is above the puller's ceiling, so that row does not actually feed a 75 party unless some other listed mob is up at 76-80. That second check was not done mob by mob. Assumption: Lufaise is not the first farm.

Vendor price below is `BaseSell`, what an NPC pays the player (`item_basic.sql` 29 and the comment at 142-148). Player prices sit above that. None of these are exclusive.

### Normal mobs a 75 party can already reach

These are in the three 66-75 camps, or one step outside them.

| Item | Why players buy it | Where | Level | Drop | Vendor |
| --- | --- | --- | --- | --- | --- |
| Scorpion claw, scorpion shell, HQ scorpion shell | Bonecraft. HQ shell is the money drop. | Halvung, Antares. 17 spawns, respawn 960s, aggressive (`halvung/mobs.yaml` 105-135, spawn example 2775-2778). Already named in the Halvung camp (`bot_camps_data.h` 56). | 77-79 | Claw very common, shell uncommon, HQ shell rare (`125-131`) | 273, 426, 3420 (`item_basic.sql` 914-915, 1469) |
| Apkallu feather, apkallu egg | Clothcraft and cooking. | Mount Zhayolm, Zhayolm Apkallu. Links (`mount_zhayolm/mobs.yaml` 1802-1814). In the camp list. Example spawn 2412-2414. | 70-74 (70-71 only on the puller's fallback) | Feather very common, egg uncommon | 153, 250 (`2145`, `5387`) |
| Wamoura cocoon | The clothcraft input. Wamoura silk is not a drop (no `spool_of_wamoura_silk` in any `mobs.yaml`); silk is crafted. | Mount Zhayolm, Wamoura Prince. Links (`1695-1703`). In the camp list. Example 2313-2315. | 79-81. 81 is one level past the puller's +5 cap, so some of the pack is in range and some is not. | Uncommon | 39 (`2169`) |
| Fiend blood | Alchemy. | Mount Zhayolm, Volcanic Leech. Links (`1562-1568`). In the camp list. 10 spawns; example 2193-2195. | 72-75 | Uncommon | 121 (`942`) |
| Revival tree root | Alchemy, despite the low vendor price. | Mount Zhayolm, Phasma. Spawns only at night, 20:00-04:00 (`mount_zhayolm/mobs.yaml` 1141-1149; `spawn_handler.cpp` 71-73). In the camp list. Example 1909-1912. | 73-76 | Uncommon | 52 (`958`) |
| Fire cluster, earth cluster | High-quality synths. Each kill rolls one guaranteed cluster and two extra common rolls. | Mount Zhayolm elementals. Weather spawns only (`547-578` fire, `417-423` earth). Examples 2080-2082 and 1970-1972. | 74-76 | Always, plus common | 200 each (`3996` for fire) |
| Black tiger hide, black tiger fang | Leather and bone. | Aydeewa Subterrane, Cave Tiger. Respawn 960s (`aydeewa_subterrane/mobs.yaml` 240-263). In the camp list. Example 2624-2626 is 73-75; the pack runs 73-76. | 73-76 | Fang common, hide uncommon | 430, 350 (`902`, `879`) |

### Normal mobs worth a farm list, outside today's camp rows

A level-75 party is not sent here by `pickTableCamp`, because the camp row's high end is under 75. The mobs themselves are in the pull window. These are the second farm, not the first.

| Item | Why | Where | Level | Drop | Vendor |
| --- | --- | --- | --- | --- | --- |
| Cockatrice skin, cockatrice meat | Leather and cooking. Lots of spawns. | Cape Teriggan, Sand Cockatrice (`cape_teriggan/mobs.yaml` 1029-1056). The Cape camp row is 57-66 (`bot_camps_data.h` 48). Example spawn 1775-1778. About 53 spawns. | 71-74 | Meat common, skin uncommon | 200, 589 (`4326`, `872`) |
| Manticore hide, hair, fang | Leather, cloth, bone. | Cape Teriggan, Greater Manticore (`651-682`). Example 2504-2506. About 29 spawns. | 76-79 | Hair common, hide uncommon, fang rare | 210, 760, 630 (`1159`, `1112`, `1119`) |
| Marid hide | Leather. ToAU zone. The template has no content tag, and with `RESTRICT_CONTENT` at 0 the zone is loaded. | Wajaom Woodlands, Marid (`wajaom_woodlands/mobs.yaml` 2115-2141). Wajaom's camp row is 58-67. Example 3912-3914. 8 spawns. | 77-78 | Common | 1900 (`2147`) |
| Boyahda moss, tree cuttings, great boyahda moss | Alchemy and woodworking. Wisteria lumber on the same table is woodworking, vendor 1325 (`item_basic.sql` 1410). | Boyahda Tree, Elder Goobbue. Links (`the_boyahda_tree/mobs.yaml` 415-449). Camp row is 55-64. Example 2147-2149. About 30 spawns. | 74-77 | Moss and cuttings very common, great moss rare | 307, 519, 825 (`937`, `1233`, `1260`) |
| Malboro vine | Alchemy. Thin camp, four roses. | Boyahda, Demonic Rose (`382-413`). Example 2943-2945. | 75-78 | Very common | 241 (`938`) |
| Demon horn, demon skull | Bone. Only two demons, and they link. | Uleguerand Range, Dread Demon (`uleguerand_range/mobs.yaml` 317-357). Camp row is 61-70. Example 2182-2185. | 75-77 | Horn uncommon, skull rare (5%) | 666, 3562 (`920`, `904`) |
| Wyvern skin, wing, scales | Leather and bone. The top of the pull window. | Kuftal Tunnel, Ladon (`kuftal_tunnel/mobs.yaml` 803-832). Camp row is 59-68. Example 2152-2154. 4 spawns. | 80-82. A 75 party is allowed up to +5, so 80 is in and 81-82 is not (`bot_pull.cpp` `toughestGap` 620-624). | Skin uncommon, wing and scales rare | 960, 1987, 1040 (`item_basic.sql` 1118, 1120, 884) |
| Light cluster | Sky synths. Ru'Aun is on this server (zone 130, `data/enums/zone.yaml` 141) and is not in the module's after-era list (`bot_world.cpp` 30-35, which only drops Abyssea and zone ids 256 and up). | Ru'Aun Gardens, Light Elemental. Normal respawn, not weather (`ruaun_gardens/mobs.yaml` 560-587). Example 1568-1570. 4 spawns. | 78-79 | Always, plus two common rolls | 1000 (`4002`) |
| Ice cluster, dark cluster | Same idea as fire clusters, but weather-gated and a worse camp fit. | Uleguerand ice elementals are weather spawns at mixed levels 64-84 (`uleguerand_range/mobs.yaml` 619-650). Caedarva dark elementals are weather, two spawns at 74-76 (`caedarva_mire/mobs.yaml` 345-376 and 3448-3450). | — | Always | 400 and 1000 |

Buffalo hide (vendor 1900, `item_basic.sql` 1624) drops from Uleguerand Buffalo at 62-65, which is below even the puller's fallback of -9. It is a real crafting hide and a bad target for a level-75 party.

### NMs, later

These drops are sellable. The mobs are not something today's puller will touch, and several are scripted pops a party cannot start by walking up.

| Item | Mob | Why it waits |
| --- | --- | --- |
| Spool of malboro fiber (vendor 5000, cloth, `item_basic.sql` 855) | Voluptuous Vivian, Boyahda, notorious, level 80-81 (`the_boyahda_tree/mobs.yaml` 1269-1305, spawn 3076-3078). Fiber is a 5% drop. Vine is the guaranteed drop. | Notorious, so `campMob` and `pullable` skip it. One level past +5. The template respawn is 300 seconds, which is a placeholder timer, not a two-day HNM. How it actually pops was not traced past the yaml. |
| Behemoth hide (vendor 750, leather, `878`) | Behemoth, level 70, scripted, 65,000 HP (`behemoths_dominion/mobs.yaml` 28-62, spawn 709-711). | Same coordinates as King Behemoth, level 85 (`712-715`). Both are `scripted`. The Behemoth script sets a 90-second idle despawn (`scripts/zones/Behemoths_Dominion/mobs/Behemoth.lua` 10-15). Tongue is exclusive and rare (`item_basic.sql` 1523). Savory shank is rare and no-auction (`3337`). Hide is the piece that can be sold. |
| Khimaira horn, mane, tail (2100, 780, 1400; `2367-2369`) | Khimaira, Caedarva, scripted, true sight, 76,000 HP (`caedarva_mire/mobs.yaml` 973-1010). Horn, mane, and tail are always. | Scripted. Seveneyes and Hauteclaire on the same table are exclusive (`item_basic.sql` 16527 and 15437). |
| Cerberus claw and hide (2850 and 780; `2164-2165`) | Cerberus, Mount Zhayolm, notorious, level 85, respawn 172800 seconds (`mount_zhayolm/mobs.yaml` 187-227, spawn 3375-3377). | Ten levels over the party. A two-day timer. Not a first NM. |
| Dragon talon, dragon scales, dragon meat | Fafnir is level 90 and scripted (`dragons_aery/mobs.yaml` 118-148). Seiryu's meat and talon are on a sky god that also drops exclusive weapons (`ruaun_gardens/mobs.yaml` 651-669). | Leave the sky gods to players. The owner already plans Sky as a player run, not a bot camp. |

Sea is on this server: Al'Taieu 33, Hu'Xzoi 34, Ru'Hmet 35 (`data/enums/zone.yaml` 44-46). One-byne and hundred-byne bills are not exclusive (`item_basic.sql` 1451-1452, no-sale, vendor 0), but the drops found for them are on Dynamis mobs, not in the Sea zones. Dynamis zones are type `dynamis` (`dynamis_jeuno/zone.yaml` 3), and `findCamps` only looks at outdoors and dungeon (`bot_world.cpp` 41-46), so a camp walk will not wander into Dynamis. Do not farm Dynamis currency for bazaars in this job. Einherjar's zone, Hazhalm (78), is not a field camp either.

### What not to sell

- Any exclusive drop. The price packet ignores it.
- Seals and crests, as above.
- Lanolin cube from the rams: exclusive (`item_basic.sql` 549). Ram skin and ram horn are sellable (`877`, `913`) but the rams are level 82-84.
- Gear the bot is wearing, food and medicine it uses, crystals and bait it still needs, and HELM tools. Restock already keeps a small medicine set and refuses to delete fish and craft goods during a trip (`bot_gear.cpp` 1167-1178). After the trip, the same function deletes non-equipment once fewer than 5 slots are free. A bazaar that does not also stop that purge will list an empty bag.

## 3. What a level-75 party can already do

The pool caps jobs at 75 (`bot_pool.cpp` 826). Parties form when `bots.BOT_PARTIES` is on: a leader invites one bot at a time, tank, then a healer from level 15, then one support, then damage, and stops at 6 (`bot_module.cpp` `formParties` around 1116-1173). Job changes, when `bots.JOB_CHANGE` is on, can move a member onto the job that slot wants (`bot_gear.cpp` `partyJob` / `takeJob`, and `canChangeJob` around 772). That change happens in town.

Camps come from `bot_camps_data.h`. For a party whose level is inside a row, `campMob` keeps a mob only if it is type Normal, alive, spawned, not a pet, and between party level +1 and +5 (`bot_ai.cpp` 1259-1267). The puller then applies its own window: usually 3 under to 5 over, and 9 under if nothing else is up (`bot_pull.cpp` 129-130 and 620-629). It will not pull a mob that is engaged or already claimed (`593-595`), or one a real player is fighting, has claimed, or is standing within `bots.PLAYER_LEEWAY` of (`bot_world.cpp` `leaveForPlayers` 272-308). It prefers a mob with no other monster within 8 yalms, because that one might link (`bot_pull.cpp` 128 and 675-680). The server's default link radius is 10 (`mobutils.cpp` 1551, `mob_entity.cpp` `CanLink` 469). A pair standing 9 yalms apart looks safe to the puller and still links.

A wipe of a bot-only party copies the camp and walks back for at most 10 minutes (`bot_ai.cpp` 105, `rememberCamp` 920, `startReturn` 933). A party with a real player does not take that walk.

That is enough to grind the Halvung, Zhayolm, and Aydeewa camps. It is not enough to farm them for sale.

Missing for a normal-mob farm:

- Lotting. A party treasure pool holds 10 items and sits for 5 minutes if nobody lots (`treasure_pool.cpp` 36, `treasure_pool.h` 40, `checkTreasureItem` 486-489). A solo character is handed the drop immediately (`265-267`). A party of six is not. If nobody lots, the item then goes to a random member who has room and does not already own a rare copy (`524-548`). The lot packet is `GP_CLI_COMMAND_TROPHY_ENTRY` 0x041 (`0x041_trophy_entry.h` 26-29); the server rolls 1-999 (`0x041_trophy_entry.cpp` 40). Pass is 0x042. Nothing in this module sends either. A farm that kills faster than the pool drains will push old drops out and scatter the rest at random. The farm party has to lot, and pass on exclusive items and on anything it will not sell.
- The purge. `bot_gear.cpp` 1167-1178 deletes leftover inventory so the bag can restock. There is no NPC sell (`bot_ai.cpp` 100). Farm goods have to be marked kept, the way fish and crystals already are during a trip.
- A target list. `campMob` follows the leveling camp's names and the +1 to +5 band. Antares at 77-79 fits a 75 party. Apkallu at 70-71 and Ladon at 82 do not. A farm wants a named list and a wider band on that list only, so it does not also pull every even-match mob in the zone.
- Weather and night. Elementals and Phasma are already skipped when they are not spawned, because `campMob` requires `IsSpawned`. The party still needs another target in the same zone so it does not stand in an empty camp until the weather changes.
- Linking camps. The 8-versus-10 yalm gap means a farm of apkallu, leeches, or demons should refuse a crowded target outright, instead of taking it when it is the only one in range.
- Bags and the trip home. Nothing today leaves a camp because the bag is full of things worth keeping. Full bags stop gathering (`bot_ai.cpp` `kGatherFree` 102) and then the purge throws the goods away.

Missing for an NM or a tough scripted mob, on top of that:

- Claim. The puller already skips `m_OwnerID` and anyone fighting the mob. It will also walk up to an unclaimed NM if the type check is relaxed. For an NM, "a real player is in this zone" should be enough to leave it, not only `PLAYER_LEEWAY`. A player crossing the zone to the pop is not standing on it yet.
- Spawn timers and placeholders. Lottery and windowed mobs do not use the normal respawn (`zoneutils.cpp` 828-831). A slot holds one live mob; the others wait, and a kill sets a cooldown (`spawn_slot.h` 25-36 and 55-56, `spawn_slot.cpp` `TrySpawn` 41). Behemoth and King Behemoth share a point and are both scripted. Cerberus has a 172800-second respawn. The module never reads `m_SpawnType`, `m_RespawnTime`, or the slot. It cannot wait out a window, tell a placeholder from the NM, or know that the NM is not up.
- Scripted pops. Behemoth, Khimaira, and Fafnir are `scripted`. Walking to the spawn does not pop them. Many of those pops are a trade or a timed window in Lua. That is out of scope until the NM phase, and some of it should stay out of scope so players keep the HNMs.
- The type filter. `unpullable` returns "special" for anything that is not `MobType::Normal` (`bot_pull.cpp` 601-603). Notorious is `0x02` (`data/enums/mob_type.yaml` 13). A whitelist has to bypass that on purpose, for named NMs only.

## 4. Teams

Three parties of six at level 75, not four. Four parties is 24 characters, and the later player events want 18-36 level-75 bots in total. Three farm parties is 18, which is the low end of that range and leaves room for people to join a real player's Dynamis. The first build is one party. The other two stay off until that one sells.

They are not the leveling recruiter. `formParties` fills whoever is near the leader's level and then that party goes to a leveling camp. A farm party is a separate list: six bots already at 75, invited the same way (tank, healer, support, three damage), using `partyJob` / `takeJob` when `JOB_CHANGE` is on. One of the damage slots should be a thief when the pool has one, because treasure hunter multiplies the drop roll (`mob_entity.cpp` 1141-1149). If `JOB_CHANGE` is off, the party is whoever is 75, which may be six jobs that cannot hold Halvung. That is a risk, not a second system.

Where they farm, in order, one zone at a time:

1. Halvung, Antares. Best match for the current camp and the current pull window. Claws and shells.
2. Mount Zhayolm. Apkallu, volcanic leeches, wamoura princes that are level 80 or under, Phasma only while the night window is open, fire and earth elementals only while weather has them up. If none of those are up, skip to Aydeewa rather than pulling whatever else is nearby.
3. Aydeewa Subterrane, cave tigers.

That is one loop. A run ends when any member has fewer than 3 free inventory slots, or when `ENDGAME_RUN_MINUTES` is up, whichever comes first. Default 60 minutes. Then the whole party `travel()`s to Lower Jeuno. `travel` already sets the destination and asks the zone to move them (`bot_ai.cpp` 4141-4162). `townFor` returns a nation city, or Upper Jeuno only for an unknown nation (`2492-2500`), so the farm must name Lower Jeuno (zone 245, `data/enums/zone.yaml` 256) itself.

They do not take Cape Teriggan, Wajaom, Boyahda, Uleguerand, Kuftal, or Ru'Aun until a second party exists. Those need an explicit target list because the camp table will not send a level-75 party there. The third party is the one that may add Ru'Aun light elementals. It does not add sky gods, Sea, Dynamis, or Einherjar.

A wipe uses the existing 10-minute walk back. If the bag is the reason they left, they do not walk back to the camp; they go to Jeuno.

## 5. Bazaar selling

### Who stands where

Jeuno here is Lower Jeuno (245), Port Jeuno (246), and Upper Jeuno (244). All three have the auction-house zone flag (`lower_jeuno/zone.yaml` 4, and the same `misc` line in `port_jeuno/zone.yaml` and `upper_jeuno/zone.yaml`). Ru'Lude Gardens (243) also has an auction house (`rulude_gardens/npcs.yaml` 723, counter at `-74.739, 5.589, 0.746`). Leave Ru'Lude clear. Players meet there for the endgame content this job is not farming.

Sellers stand still. They do not use the citizen routes. They do not stand on an NPC, and they do not stand on the auction counters.

Lower Jeuno is the farmers and anyone selling general mats. The four auction counters are at (`lower_jeuno/npcs.yaml`):

- `-16.089, -0.101, -32.041` (2006)
- `-13.752, -0.101, -27.704` (2017)
- `-11.264, -0.101, -23.385` (2028)
- `-8.674, -0.101, -19.042` (2039)

The row starts about 12 yalms southwest of the first counter, near `(-21, 0, -43)`, and steps about 3 yalms apart so six characters are a line and not a stack. The mog-house door is up at `(43.944, -9.359, 88.580)` (`lower_jeuno/zone.yaml` 31-34), and the chocobos are down at about `(-85, 0, -199)` (`npcs.yaml` 2050). Both are far from that row. Assumption: that ground is walkable and is the street side of the counters, not the inside of the AH building. The yaml does not say which side of the counter is open. Confirm on the test server before anyone stands there, and move the row if it clips a counter or a wall.

Port Jeuno is the fishers. Do not stand on the guide stone at `(-149.990, -3.000, 0.000)` (`port_jeuno/npcs.yaml` 1319-1321) or on Gekko at `(-66.816, 7.979, -5.427)` (20-22). A row near `(-80, 8, -20)` is about 20 yalms from Gekko. Assumption: that tile is floor. Same test-server check.

Upper Jeuno is the crafters and gatherers. Do not stand on the guide stone at `(25.136, -3.000, -41.313)` (`upper_jeuno/npcs.yaml` 1586-1588). A row near `(10, -3, -55)` is about 20 yalms from it. Same assumption.

If two sellers would occupy the same spot, the later one takes the next step in the row. Nobody stands in a doorway, on a zoneline, or within 8 yalms of an NPC `at` position.

### What gets a price

For each inventory slot from 1 up, if the item is not exclusive, not currency, not equipped, not in the kept set (medicine, ammo, ninja tools, rod, bait, HELM tool, synth crystals the bot still uses), and the bot has at least 3 free slots left after the listing, set a price. Exclusive items are skipped because the server would ignore them anyway. Leave the kept set unpriced so restock and the next trip still work.

The comment is one shared line, 120 bytes or fewer, set with 0xDE before the price menu. Default text is in the settings. Something plain: the bot's name is already over its head.

### Price

Floor is `BaseSell`. Listing under what an NPC pays is worse than vending, and this module still has no vendor sell, so underpricing also strands the item. Items with `BaseSell` 0 (no-sale goods such as byne bills) have no floor; they use the history or the override only.

Above the floor, in this order:

1. If `auction_house` has recent sold rows for that item (`sale` not 0, `sell_date` set; the buy path writes those in `auctionutils.cpp` 293), use the median of the last 10. The client's "AH history" packet is not this. `OpenListOfSales` loads the seller's own current listings, at most 7 (`auctionutils.cpp` 91-98). Market price is a query the module can run because it is already in the map process. There is no packet for it.
2. Else a small override table for the items in section 2, so a cluster is not stuck at 4 times 200 gil while players are paying more. The table is data, not a guess baked into the puller. It starts empty and the markup applies until someone fills it.
3. Else `BaseSell` times `BAZAAR_MARKUP` (default 4). Four is a starting guess for crafting mats. It will be wrong on some items. The override table is how that gets fixed without a code change.

Bots in the same zone can read each other's `getCharPrice` on the character object. No need to send 0x105 to browse a bot. If another bazaar in the zone, bot or player, has the same item priced above the floor, list at 1 gil under that price, and never under the floor. That stops the bots from all posting one number, and it stops them from racing to 1 gil. Do not scan bazaars in other zones. Buyers in Jeuno are in this zone.

### How long they sit, and what happens to leftovers

Default sit is 120 minutes (`ENDGAME_SIT_MINUTES`). A sale that empties the bag ends the sit early. The party then goes out again if `ENDGAME_FARMERS` is on. A crafter, fisher, or gatherer goes back to that trip.

Unsold stock stays in the bag, still priced, for the next sit. It is not deleted. Moving it to the AH is a later switch, `BAZAAR_TO_AH`, default off. When that is on, after the sit, each seller lists up to 7 leftovers that are not no-auction, pays the AH fee, and stops at `AH_LIST_LIMIT`. The rest stays on the bazaar. This does not depend on a future "AH job" for the packet: the list path is `auctionutils::ProofOfPurchase` / `SellingItems` via the 0x04E client packet (`auctionutils.cpp` 56 and 134). It does depend on the seller having the gil for the fee and a free listing slot. If the gil is over 900,000,000, stop taking new prices so a sale cannot fail on the gil cap. What to do with a bot that rich is an open question. Do not delete the gil.

Crafters, fishers, and gatherers follow every rule in this section. Their output is the same kind of stack. They use Port or Upper as above. They do not join a farm party. Phase 1 is only them.

## 6. Real players first

Today's rule already covers a normal camp: do not pull a mob a real player has claimed, is fighting, or is standing within `PLAYER_LEEWAY` of (`bot_world.cpp` 272-308). Keep that.

Add three farm rules.

- If a real player is within `PLAYER_LEEWAY` of the camp, the party does not pull. It waits, and if the player is still there after a few minutes it moves to the next zone in the rotation. The camp is not "ours" for the afternoon.
- After any pull is skipped because of a player, the party leaves that camp for `ENDGAME_YIELD_MINUTES` (default 20) even if the player walks off. That leaves the respawns (Antares is 16 minutes, tigers are 16 minutes, a lot of the others are 5).
- For an NM, once that phase exists: if any real player is in the zone and not in the bot party, do not claim the NM. Do not stand on a placeholder while they are there. Do not take every window. A scripted HNM (Behemoth, Khimaira, the sky gods, Cerberus) is not on the list until the owner says so, and the default for that list is empty.

Normal camps are shared because the party rotates and yields. They are not shared if six bots sit on Antares all day. One party, three zones, is the cap that keeps that from happening. A second and third party must take different zones at the same time, not follow the first into Halvung.

## 7. Settings

All of these default off or to a number that means off. Each one does nothing unless `bots.ENABLED` is already on. Turn them on the test server before anywhere else. Names match the existing `bots.*` settings.

| Setting | Default | Meaning |
| --- | --- | --- |
| `bots.BAZAAR` | false | Crafters, fishers, and gatherers price their output and stand in Jeuno. Also the switch farm parties use once they have stock. Off: nobody prices anything, and the inventory purge stays as it is. |
| `bots.ENDGAME_FARMERS` | 0 | How many level-75 farm parties to run. 0 is off. The first test is 1. The design cap is 3. |
| `bots.ENDGAME_RUN_MINUTES` | 60 | Longest a farm stay lasts before Jeuno. A full bag still ends it sooner. |
| `bots.ENDGAME_SIT_MINUTES` | 120 | How long a seller stands after pricing. |
| `bots.ENDGAME_YIELD_MINUTES` | 20 | How long a camp is left alone after a real player is there. |
| `bots.BAZAAR_MARKUP` | 4 | Times `BaseSell`, used when there is no AH median and no override. |
| `bots.BAZAAR_MESSAGE` | `Selling.` | The 0xDE comment. Truncated to 120 bytes. |
| `bots.ENDGAME_NM` | false | Allows the notorious whitelist. The whitelist ships empty. |
| `bots.BAZAAR_TO_AH` | false | After a sit, move unsold, auction-legal stacks onto the AH, up to 7. |

`JOB_CHANGE` and `BOT_PARTIES` stay their own switches. A farm party wants both on. The farm setting does not force them.

Sitters are left out of session logout and out of the rotate logout while they are on the Jeuno row with a price set. That is the same idea as `canEndSession` skipping citizens (`bot_module.cpp` around 2482). A sitter with an empty bazaar is a normal bot again and can log out with everyone else.

## 8. Phases

### Phase 1. Crafter, fisher, and gatherer bazaars

The smallest thing that puts a bot in Jeuno with a real listing.

Needs: `bots.BAZAAR`. Send 0xDE, then 0x10B with `AllListClearFlg` 0, then 0x10A per slot, then 0x109. Walk to the Port or Upper row in section 5. Exempt the sitter from logout. Stop the purge from deleting priced stacks and from deleting craft, fish, and gather goods that are waiting to be priced. Skip exclusive, currency, equipment, and the kept set. Price with the floor and the markup. No farm party, no lotting, no NM.

Done when a test character can see the icon, open the bazaar, buy one stack, and the bot's inventory and gil match.

### Phase 2. One party on normal high-level mobs

Needs: `ENDGAME_FARMERS` 1, plus phase 1. A party of six at 75, jobs from the existing role picker. Lot with 0x041 on anything that is not exclusive and not rare-already-owned; pass the rest with 0x042. Keep the farm drops. Rotate Halvung, Mount Zhayolm, Aydeewa. Yield when a player is on the camp. `travel` to Lower Jeuno, price, sit, go out again. Do not widen `pullable` for the whole module. Widen it only for this party's named targets, and refuse a target with a neighbor inside 10 yalms.

Done when the party comes home with scorpion shells or claws, lists them, and a player can buy one, and when a player standing on the camp makes the party leave.

### Phase 3. NMs

Needs: `ENDGAME_NM`, and a whitelist that starts empty. The first name on it, if the owner wants one, is Voluptuous Vivian or Behemoth, not Cerberus and not a sky god. Code has to read spawn type, respawn, and the slot, and it has to skip the NM when any real player is in the zone. Scripted pops stay manual until someone writes the specific trade or window for that one mob. This phase does not add a pop-item bot.

### Phase 4. The other parties, then the AH

Needs: `ENDGAME_FARMERS` 2, then 3, on zones the first party is not in. The second party is the one that may use Cape Teriggan, Wajaom, and Boyahda. The third may use Ru'Aun light elementals. `BAZAAR_TO_AH` turns on only after phase 1 has been bought from by a real player, so unsold stock has a place to go that is not a second bazaar sitting forever.

## 9. Risks and open questions

- Seals cannot be sold. If the goal was "bots bring seals to Jeuno," bazaars and the AH both refuse them. They would have to be traded or dropped, which this design does not do.
- `BAZAAR_MARKUP` of 4 will misprice something. Clusters vendor at 200 and sell for more to crafters; HQ shells vendor at 3420 and may not want a times-four. The override table and the AH median are the fix. Who fills the override table is open.
- The Jeuno coordinates are offsets from NPC positions, not a navmesh check. The first test is "can the bot stand there without clipping the AH or a wall."
- A farm party with `JOB_CHANGE` off may not be a party that can kill Antares. The setting does not turn job changes on by itself.
- Lotting every drop makes the bots compete with a real player who joins the party. A bot-only party can lot. A party that has picked up a real player should pass, and should stop the farm rotation. The existing wipe-return already treats a real member as "not a bot party" (`bot_ai.cpp` `partyIsBots` 901). The farm should do the same and go back to following that player.
- The 8-yalm link check is short of the server's 10. Fixing it only for farm targets avoids changing every leveling pull. Changing the shared constant would make leveling parties more timid.
- Weather elementals and night Phasma make Zhayolm look empty for long stretches. The rotation has to leave rather than pull the rest of the zone.
- Gil near 999,999,999 fails the sale and the item stays listed. There is no plan yet for a bot that has more gil than it can hold.
- Vivian's 300-second respawn and Behemoth's scripted pop were not fully traced. Treating either as "walk up and it is there" would be wrong. Phase 3 starts by reading the spawn, not by engaging.
- Sky, Sea, ToAU, and Abyssea are in this tree and, with the default `RESTRICT_CONTENT` of 0, they load. The module already refuses Abyssea and zone ids 256 and up. It does not refuse Ru'Aun or Al'Taieu. This design only uses Ru'Aun light elementals, and only on the third party. If the live server turns restriction on and turns those expansions off, the Marid and the light clusters simply are not there, and the first party (Halvung, Zhayolm, Aydeewa) is unchanged.
- How many level-75 bots the pool actually has is not in the code. Three parties of six assumes eighteen of them. If the pool has fewer, `ENDGAME_FARMERS` stays at 1.
