# JOB_EQ notes

Two RDM bots punched because a job change emptied the main slot and, with `PLAYER_ITEMS` on, nothing put a weapon back before they joined a party.

`PLAYER_ITEMS` off is unchanged: `prepare` still creates the planned piece.

## Cause

A main-job change runs `charutils::RemoveAllEquipment` (`bot_gear.cpp:953`), the same call as `GP_CLI_COMMAND_MYROOM_JOB`. That unequips every slot. The items stay in the inventory. `charutils::CheckUnarmedWeapon` (`charutils.cpp:6318`) then puts bare hands in the main slot. A job with any hand-to-hand rank uses the fist weapon (`charutils.cpp:6333`), which is most jobs, so an empty main slot looks like punching.

`prepare` does not delete that old weapon on the job change, because the slot is already empty, so the `delItem` line never runs. With `PLAYER_ITEMS` on it only equips the planned id, and only when the bag already holds that exact id. RDM's plan is a sword (`preferredSkills`, `bot_gear.cpp:100`). A WAR's axe is not wearable by RDM. A THF's dagger is wearable, and it stayed in the bag, and the main slot stayed empty.

The want list cannot catch this. `considerWants` (`bot_ai.cpp:7138`) runs only while the bot has no party, is not fighting, and is not already on a trip, and then at most once every five minutes (`bot_ai.cpp:7157`). A bot that changes job and is invited goes into the party and never shops.

## What changed

`PLAYER_ITEMS` on only. MNK and PUP count as armed with nothing in the main slot (`bot_gear.cpp:1102`, `bot_gear.cpp:1970`).

### Keep a weapon the new job can wear

`prepare` (`bot_gear.cpp:1469`) still equips the planned piece when the bag has it. When it does not, it equips the best piece already in the bag for that slot: main hand by the job's weapon skill, then damage per delay; head, body, hands, legs, feet, and waist by the armour score. A shield fills the sub slot only when the plan wants one. That equip does not delete the previous weapon. An axe left in the bag is still there for a change back. A main-hand weapon the job cannot wear is unequipped, and the item stays in the bag.

So a RDM who still has a sword or a dagger from WAR or THF puts that on. The onion dagger from character creation is equipped the same way.

### Weapon before a party or an activity

`holdForWeapon` (`bot_gear.cpp:2188`) runs while `PLAYER_ITEMS` is on and the main slot has nothing this job can wear.

The buy is the existing shop trip (`shopForSupplies` with `playerWant` and `ownGil`). `ownGil` (`bot_shop.cpp:792`, `bot_shop.cpp:933`) spends the bot's gil. The shop reserve is not applied to this buy. The weapon is the best one a vendor sells that this job and level can wear: preferred skill first, then a vendor in this zone, then the home nation, then damage per delay, then the lower price. A copy the bot cannot pay for is not counted. A buy is equipped in the same call, once the gil row shows the charge (`wearOwned`, `bot_gear.cpp:1347`, from `bot_shop.cpp:643`). `regear` still runs `prepare` on a later tick.

- A bot party invite is not accepted until that weapon is on (`bot_ai.cpp:8125`).
- A real player's invite waits two minutes. A later invite from someone else starts that wait over. Then the bot joins. The log reason is `party invite`.
- Solo and farm already running are stopped. Once the buy and the job fallback have failed, the bot can sell, fish, gather, and hunt so it can earn gil. The retry is once a minute.
- While the bot is in a party and still has nothing to swing, once an hour: `bots: <name> has no <weapon type> for <job> (in a party)`. The next time that party is idle in a town, the bot buys from a vendor in that town.

The weapon word is the job's first preferred skill: `sword` for RDM, `great axe` for WAR, and the same for the rest (`bot_gear.cpp:1107`).

### Job change buys the weapon, then cheap armour

`takeJob` (`bot_gear.cpp:1788`), before the mog-house change, refuses a job that needs a weapon when the bag has none and no open vendor sells one the bot can pay for. A closed vendor is not a refusal. The change still happens and the buy waits.

If the job they are on also cannot fight, `suitedJob` (`bot_gear.cpp:1236`) picks the previous job when that job can fight with what is in the bag, else MNK, else PUP, else any unlocked job that already has a weapon. The log reason is `weapon`. The job that was asked for is still refused, so a party looking for a healer does not invite the bot who just became MNK.

`markJobChange` (`bot_gear.cpp:1090`) does not send them to a starting area yet. `armGear` holds that walk. After the weapon is on, one shop trip buys the cheapest vendor piece for each empty head, body, hands, legs, feet, and waist slot, if gil remains (`bot_shop.cpp:882`). Then the starting-area walk is set, the same rule as before.

If the buy cannot be done (`no gil`, `no vendor`, `vendor closed`), the same fallback runs once, from town, inside the job-change wait (`gearRevert`, `bot_gear.cpp:819`). The hourly line is `bots: <name> has no <weapon type> for <job> (<reason>)` (`bot_gear.cpp:1984`). A closed vendor is retried; the bot is not moved off the job for that.

## Fresh start

A reset character gets the starting equipment from `xi.player.charCreate` (`scripts/globals/player.lua:45`), which is what a new player of that race and job gets. It is not a row inserted by this module.

The reset SQL already sets `chars.titles` NULL, so the first login is a first login. `luautils::OnGameIn` (`luautils.cpp:2664`) treats a character with no New Adventurer title as needing `charCreate`. The bot's login packet is `GP_CLI_COMMAND_LOGIN` (`bot_module.cpp:2471`), and the handler calls `OnGameIn` (`src/map/packets/c2s/0x00a_login.cpp:125`). FRESH_START bodies are a starting job, so the title is not pre-added (`bot_module.cpp:2377`). `charCreate` runs. `prepare` runs after that packet (`bot_module.cpp:2484`) and equips a weapon the job can wear that `charCreate` just put in the bag.

Race gear is equipped by `charCreate` (`player.lua:51`). Job gear is put in the inventory and not equipped (`player.lua:59`). The nation ring is added only when the character's nation is that race's home nation (`player.lua:78`).

### Race (`player.lua:11`)

| Race | Body | Hands | Legs | Feet |
| --- | --- | --- | --- | --- |
| Hume M | Hume Tunic 12631 | Hume M Gloves 12754 | Hume Slacks 12883 | Hume M Boots 13005 |
| Hume F | Hume Vest 12632 | Hume F Gloves 12760 | Hume Pants 12884 | Hume F Boots 13010 |
| Elvaan M | Elvaan Jerkin 12633 | Elvaan Gloves 12755 | Elvaan M Chausses 12885 | Elvaan M Ledelsens 13006 |
| Elvaan F | Elvaan Bodice 12634 | Elvaan Gauntlets 12759 | Elvaan F Chausses 12889 | Elvaan F Ledelsens 13011 |
| Tarutaru M | Tarutaru Kaftan 12635 | Tarutaru Mitts 12756 | Tarutaru Braccae 12886 | Tarutaru Clomps 13007 |
| Tarutaru F | Tarutaru Kaftan 12635 | Tarutaru Mitts 12756 | Tarutaru Braccae 12886 | Tarutaru Clomps 13007 |
| Mithra | Mithran Separates 12636 | Mithran Gauntlets 12757 | Mithran Loincloth 12887 | Mithran Gaiters 13008 |
| Galka | Galkan Surcoat 12637 | Galkan Bracers 12758 | Galkan Braguette 12888 | Galkan Sandals 13009 |

Ids are `scripts/enum/item.lua` (`HUME_TUNIC` at line 5822, and the matching names below it).

Home nation on that same table: Hume and Galka Bastok, Elvaan San d'Oria, Tarutaru and Mithra Windurst.

### Job (`player.lua:29`)

| Job | In the inventory |
| --- | --- |
| WAR | Onion Sword 16534 |
| MNK | White Belt 13184 |
| WHM | Onion Rod 17068, Scroll of Cure 4608 |
| BLM | Onion Staff 17104, Scroll of Stone 4607 |
| RDM | Onion Dagger 16482, Scroll of Dia 4606 |
| THF | Onion Knife 16483 |

MNK has no weapon. Bare hands are how a monk fights. The belt is equipped by `prepare` when it is the waist piece in the bag.

### Nation ring (`player.lua:22`), only in the race's home nation

| Nation | Ring |
| --- | --- |
| San d'Oria | San d'Orian Ring 13495 |
| Bastok | Bastokan Ring 13497 |
| Windurst | Windurstian Ring 13496 |

`charCreate` also adds the nation map, the six starting-job gestures, fame, `START_GIL` when gil is lower (`player.lua:139`), and the New Adventurer title. When `NEW_CHARACTER_CUTSCENE` is 0 it also adds the Adventurer Coupon 536 (`player.lua:143`). Those follow the server settings. This module does not add them again.

## FIX_EQ2 (live soak, 16:48–17:03)

Jipha RDM5 started at 2331 gil with main NONE and bought a Bronze Sword for 278g, then a Shortbow for 44g, and ended at 2287 with both still in the bag. Ririjiru RDM5 started at 2328, bought a Bronze Sword for 281g, and ended at 2328 with the sword in the bag. `char_equip` had no main row for either. The want lines before the sword were Najis Loop and Rabbit Mantle.

### Bought gear never equipped

`buyOne` only set `regear`. `prepare` had already run that tick, and the buy was followed in the same millisecond by `travel` (gather, or solo). `EquipItem` marks the character to save equip (`charutils.cpp:3191`) and does not write `char_equip`. The zone-out flush (`charutils.cpp:7699`) saved the empty slots. The next `LoadChar` / `LoadEquip` found no main row, and `CheckUnarmedWeapon` (`charutils.cpp:6318`) left them punching. The swords stayed in inventory slots 14 and 56. The bow stayed in slot 26.

`wearOwned` (`bot_gear.cpp:1347`) sends `GP_CLI_COMMAND_EQUIP_SET` (0x050) for each slot that has a better usable piece in a bag the equip packet allows, then `charutils::SaveCharEquip`. Empty or unusable counts as worse. A weapon is ranked by the job's skill, then damage per delay. Armour uses the armour score. A shield is the only sub piece. A fishing trip is left alone.

It runs from the buy (`bot_shop.cpp:643`) before the bot can zone, after `prepare` when the level or the job changed (`bot_module.cpp:1073`), on login and on every zone-in (`bot_module.cpp:2400` sets the flag), when a party or a fight ends (`bot_module.cpp:1067`), and when an activity stops or the bot leaves a party (`bot_ai.cpp:2439`, `bot_ai.cpp:6757`). `PLAYER_ITEMS` off does not take this path.

### Gil was not saved

The purchase log is not proof the row changed. `GP_CLI_COMMAND_SHOP_BUY::process` (`0x083_shop_buy.cpp:164`) calls `pay()`, then `give()`, then `commit()`, then logs `purchased ... [from VENDOR]` (`0x083_shop_buy.cpp:178`). `pay()` updates `char_inventory.quantity` for inventory slot 0 and then `setQuantity` (`transaction.cpp:116`). The failure check is `if (!db::preparedStmt(...))`. `executeUpdate` returns a result even when `mysql_stmt_affected_rows` is 0 (`libmariadb_prepared_statement.cpp:520`), so a write that matches no row still counts as success and memory gil drops. `give()` inserts the item (`transaction.cpp:199`) and that insert is what stayed: the swords are in the bag, and the sword gil is not. Both sword buys zoned immediately, so `LoadInventory` (`charutils.cpp:1009`) put the old quantity back. The bow was not followed by a zone, and 2331 − 44 = 2287 is the only charge still visible.

`chargeOf` (`bot_shop.cpp:474`) reads slot 0 after 0x083 (and after a guild buy, which uses the same pay). The buy is counted only when that row is at or below the memory gil. If the row is unchanged, memory is put back to the row, the added stack is removed with `charutils::DropItem` (`bot_shop.cpp:392`, the removal 0x028 uses when the recycle bin is off; with the bin on, the packet would only move the piece), and the line is not a buy. A weapon that failed this way waits a minute. If a zone within three minutes reloads the pre-charge gil anyway, `settleCharge` (`bot_shop.cpp:745`, from `bot_module.cpp:2399`) removes that piece too. Nothing is granted.

### The want list skipped the weapon

`considerWants` noted every plan piece with no vendor, craft, gather, or drop (`bot_ai.cpp:7195`) before it shopped anything. Najis Loop and the Rabbit Mantles are that note. The main slot was not forced to the front, so an empty hand did not outrank a mantle.

`claimMainWeapon` (`bot_gear.cpp:1504`) runs first. If the main slot is empty or unusable and the job is not MNK or PUP, a weapon already in the bag is equipped, otherwise the cheap vendor weapon is the shop trip. The no-source notes and the other slots wait until that hand is filled.

## Not confirmed

This tree was not compiled, and the client was not launched. The manager compiles.

Vendor prices were not checked item by item against a live shop. The buy uses `bot_shops_data.h`. Bronze sword 16535 and bronze dagger 16448 are on that table; the onion weapons are the creation items, not the vendor buy.

## Review fixes

- Free bot with no weapon and no way to buy one: `holdForWeapon` returns false after the buy and the job fallback fail. `weaponTryAt` only spaces the next ask, so the bot can sell, fish, gather, and hunt.
- Real player's invite deadline: `weaponJoinBy` is cleared when no invite is pending, and `weaponJoinFrom` restarts the two minutes when the inviter is a different character.
- Alliance invite and a bot invite that cannot buy: an alliance invite skips the weapon gate and is accepted. A bot's party invite is declined when the buy does not start, including a closed vendor, so the invite is not held and activities are not stopped every tick. A job change still treats a closed vendor as not a refusal.
- `wearOwned` deleting a better piece: it wears the plan piece when that piece is owned, and it will not put on a `skipIds`, trade-kept, or auction-held piece. With `PLAYER_ITEMS` on, `prepare` equips from the bag and does not delete the piece that came off.
- No weapon while in a party: an idle party in town starts `shopCheapWeapon` at a vendor in that town (`partyTown`). The trip is dropped when the party moves or leaves the town. It does not walk to another zone.
- Gil row missing in `chargeOf`: the purchase is left in place and recorded. The item is not removed, and memory gil is not put back, so the same gil cannot be spent twice. A reload that restores the old gil still settles the charge.
- `takeJob` weapon check: it runs before `ensureLevel`, using the level that call would store, so a refused job is not written. The fallback `takeJob` result is what the caller gets.
- `shopCheapWeapon` rank: preferred skill, then this zone, then the home nation, then damage per delay, then the lower price. A slightly stronger weapon in another nation does not win.
- `ownedMain` and `ownedForSlot`: they search the same bags `wearOwned` equips from, including the wardrobes and, when `EQUIP_FROM_OTHER_CONTAINERS` is on, the satchel, sack, and case.
- Several buys then a reload: the last nine charges are kept. A gil amount that matches the value before one of them removes that piece and every newer one.
