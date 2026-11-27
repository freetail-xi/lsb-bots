# JOB_IQ notes

`PLAYER_BAGS` defaults to false (`bots.h:273`). Off, `prepare` still grows every inventory under 80 to 80. On, that write does not run. A key bot (`endgameBot`) earns the slots from Bluffnix. A pool bot keeps the size it already has. Nothing is shrunk.

The only inventory quest on this server is the Gobbiebag chain. `changeContainerSize` of `xi.inv.INVENTORY` in quest scripts is `scripts/quests/jeuno/helpers.lua:95`. The mog-safe quests (`Give_a_Moogle_a_Break`, `Moogles_in_the_Wild`, `The_Moogles_Picnic`) grow the mog safe, not the inventory `prepare` was filling. They are not walked.

## Quests

One NPC. Bluffnix, Lower Jeuno, zone 245, id 17780762, at -43.179, 5.899, -113.002 (`data/zones/lower_jeuno/npcs.yaml:458`). The live position replaces that spot once the NPC is resolved (`bot_bags.cpp:342`).

No gil is paid to him. "Goblin Stew 880" is item 4094, an alternate turn-in of one piece instead of the four (`helpers.lua:77`). A single id means quantity 1 (`scripts/globals/npc_util.lua:928`).

Each finish adds 5 inventory slots (`helpers.lua:21`, `:95`). If the mog satchel is already larger than 0, that finish also adds 5 satchel slots (`helpers.lua:97`). A new character's satchel stays 0 unless `START_INVENTORY` is above 30 (`scripts/globals/player.lua:126`).

Talk is packet `0x01A`. The turn-in is packet `0x036`, one of each item, quantity 1. The event end is packet `0x05B`.

| Step | Event | What the bot sends |
| --- | --- | --- |
| Quest available, fame and size match | 43 (`helpers.lua:51`) | option 0, which calls `quest:begin` (`helpers.lua:57`) |
| Quest accepted, exact trade | 73 (`helpers.lua:80`) | option 0. The finish does not read the option (`helpers.lua:93`) |
| Fame short, and the era module is loaded | 42 (`modules/era/lua/quests/jeuno/the_gobbiebag_part_1_to_10.lua:44`) | option 0, then wait |

Quest ids are the Jeuno log (`scripts/globals/quests.lua:350`). Log id 3 (`scripts/enum/quest_log.codegen.lua:10`). Status is read with `charutils::getQuestStatus`. It is not written from here.

Fame in the table is the rank in each quest file. Jeuno fame is `(Sandoria + Bastok + Windurst) / 2`, capped at 2500 (`src/map/lua/lua_base_entity.cpp:8034`). The rank steps are `scripts/data/fame.lua:13`. The era module replaces those ranks only when `RESTRICT_CONTENT` is on and Seekers of Adoulin is disabled (`modules/module_utils.lua:78`). The default settings leave that module off (`settings/default/main.lua:25`, `:36`), so the ranks below are the ones the bot checks. Event 42 still backs off for an hour if the module is on and the talk is refused.

| Quest | Id | Bag before | Fame | Turn-in (one each) | File |
| --- | --- | --- | --- | --- | --- |
| Part I | 27 | 30 | 1 | Dhalmel leather 848, steel ingot 652, linen cloth 826, peridot 788 | `The_Gobbiebag_Part_I.lua:17` |
| Part II | 28 | 35 | 1 | Ram leather 851, mythril ingot 653, wool cloth 827, turquoise 798 | `The_Gobbiebag_Part_II.lua:17` |
| Part III | 29 | 40 | 1 | Black tiger leather 855, gold ingot 745, velvet cloth 828, painite 797 | `The_Gobbiebag_Part_III.lua:17` |
| Part IV | 30 | 45 | 1 | Cermet chunk 931, darksteel ingot 654, silk cloth 829, goshenite 808 | `The_Gobbiebag_Part_IV.lua:17` |
| Part V | 74 | 50 | 3 | Rhodonite 1634, paktong ingot 1635, moblinweave 1636, bugard leather 1637 | `The_Gobbiebag_Part_V.lua:17` |
| Part VI | 75 | 55 | 3 | Shakudo ingot 1738, ballon cloth 1739, iolite 1740, high-quality eft skin 1741 | `The_Gobbiebag_Part_VI.lua:17` |
| Part VII | 93 | 60 | 4 | Lynx leather 2530, adaman ingot 655, rainbow cloth 830, deathstone 812 | `The_Gobbiebag_Part_VII.lua:17` |
| Part VIII | 94 | 65 | 4 | Smilodon leather 2529, electrum ingot 2536, cilice 2537, angelstone 813 | `The_Gobbiebag_Part_VIII.lua:17` |
| Part IX | 123 | 70 | 5 | Orichalcum ingot 747, peiste leather 2538, oil-soaked cloth 2704, oxblood orb 2743 | `The_Gobbiebag_Part_IX.lua:17` |
| Part X | 124 | 75 | 5 | Molybdenum ingot 1711, griffon leather 1459, foulard 2705, angel skin orb 2744 | `The_Gobbiebag_Part_X.lua:17` |

The same rows are `bot_bags.cpp:74`. A bag that is already 80, or a size that is not that quest's start size, has no step. `START_INVENTORY` defaults to 30 (`settings/default/main.lua:114`). A higher start size skips every quest whose start size does not match.

## How a key bot does it

`onBags` (`bot_bags.cpp:759`) runs from `think` after the hourglass check. A trip that is already walking keeps the tick (`bot_ai.cpp:8341`). A new one starts only when the mission runner did not take the tick (`bot_ai.cpp:8346`, `:8350`).

The walk uses the mission runner's movement. `MOVE_MISSIONS` on (which itself needs `MISSIONS`) calls `routeToZone` (`bot_bags.cpp:593`). Off, it calls `travel` with source `"bag"` (`bot_bags.cpp:614`). That source is allowed through the same gate as `"mission"` and `"hourglass"` (`bot_ai.cpp:6438`). The last yards are `walkTo` (`bot_bags.cpp:636`).

A real player within 6 yalms of Bluffnix holds the spot for 60 seconds, then the bot leaves and tries later (`bot_bags.cpp:641`). A bot-only party is left with the existing leave packet so this character can walk (`bot_bags.cpp:574`). A party that has a real player does not start a trip, and a trip already walking is dropped (`bot_bags.cpp:787`).

The turn-in uses `seekPlayerItem` (`bot_ai.cpp:6957`), which is the same vendor, synth, gather, and hunt order as `PLAYER_ITEMS`. `PLAYER_ITEMS` does not have to be on. One missing piece is chased at a time. If that piece has no source, Goblin Stew 880 is tried once. If that has none either, the bot logs `bots: <name> bag quest waits: <item> (<reason>)` and does not try again for an hour (`bot_bags.cpp:155`, `:743`). A full bag uses the reason `bag full`. Fame short of the rank uses `Jeuno fame` in that same line. A vendor that is closed, or not enough gil, is retried in 30 seconds and is not that line.

A seek in progress keeps the mission runner from starting (`bot_ai.cpp:8346`) and keeps an empty zone from idling the bot out (`bot_ai.cpp:8463`). Bot party invites are declined while the walk or the seek is on (`bot_ai.cpp:7895`). A real player's invite still lands, and the trip then drops.

An open cutscene is finished in `bagFinish` before the generic option 0 (`bot_ai.cpp:7566`). A homepoint or survival-guide menu on the walk uses the same warp and touch options as the mission runner (`bot_bags.cpp:455`).

Logs: `bag quest accepted <name>`, `bag quest complete <name> (inventory N)`, and `bag quest stopped: <reason>` when the talk, the trade, the path, or the NPC fails. A stop waits 30 minutes.

## Key off

`PLAYER_BAGS` false: `prepare` still appends `changeContainerSize` when the inventory is under 80 (`bot_gear.cpp:1184`). `onBags` drops a leftover trip and returns (`bot_bags.cpp:761`). No talk, trade, or seek is started. Pool bots are not key bots, so they never enter the quest even with the switch on (`bot_bags.cpp:770`). With the switch on they also skip the grant, so a pool bot at 30 stays at 30 and a pool bot already at 80 stays at 80.

## Not confirmed

- This tree cannot compile, and the client was not launched. The manager compiles.
- Whether each turn-in is on a vendor, a recipe this bot can make, a HELM point, or a mob in the farm window was not checked item by item. The seek uses those tables. A miss logs the wait line.
- The event finish is assumed to run before `endCutscene` returns, the same way the hourglass purchase reads its result. If it does not, the bot logs `talk did not accept` or `trade did not finish` and waits 30 minutes.
- Lure of the Wildcat on Bluffnix is event 12 (`scripts/quests/jeuno/Lure_of_the_Wildcat_Jeuno.lua:31`). That event is cancelled and the trip stops. It was not walked.
- A key bot in a bot-only party leaves it for the quest, including an endgame farm party between pulls. A party with a real player is left alone.
- The era fame ranks (3 through 9) were not the ones compiled into the check. Event 42 covers that module if it is loaded.
