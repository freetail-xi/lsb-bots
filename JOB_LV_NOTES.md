# Job LV notes

Window read from the test server `map-server.log`: 2026-11-30 01:08:00 through 2026-12-01 13:29 (36.4 h). This job did not restart the server and did not install the patch. The log was still growing at the end of the read.

The log does not split fighting, walking to a camp, and standing in a camp with no target. There is no per-pull line. `moves on to find prey` occurred 0 times. Those three are one column, "solo", which is the whole solo activity. "Shop" is closed trips only (`goes shopping` paired with `stops shopping`). A trip still open at the end of the log is not in that column. "Other" is farm, gather, fish, craft, seeking, bazaar, and auction. "Rest" is `rests (mp` paired with `stands (`. "Dead" is `diary: died in` paired with `diary: homepointed`. "Left" is the rest of the bot's online span: the idle stand, the Gobbiebag walk, zone-line walking, and any trip that never logged a stop.

## Time breakdown

Level-ups per hour, from 01:08 Nov 30, across every bot: 473, 322, 216, 211, 207, 189, 156, 123, 126, 120, 116, 102, 93, 55, 60, 59, 45, 51, 27, 24, 29, 27, 22, 15, 18, 19, 15, 18, 15, 16, 12, 10, 9, 8, 10, 13, 3. 761 bots logged at least one `diary: reached level`. Divided by those 761, that is about 0.62 level-ups per bot in the first hour and about 0.02 per bot per hour by hour 35. Highest diary level in the window: L2 41, L3 108, L4 236, L5 154, L6 85, L7 29, L8 19, L9 47, L10 42.

Census, 215 samples of `bots: free bots:`: solo 91.5, farm 12.5, gather 2.9, fish 0, craft 0.1, seeking 0.1, bazaar 0.4, auction 0, idle 680. About 86% of free bots were idle. Idle includes a bag walk and a shop walk, because those are not activity values.

1018 bots had a diary line, an online span of at least 6 hours, and no diary level above 9 (no level-up in the window counts as still 1 after the fresh start). Their online time sums to 35973 h.

| | Hours | Share |
| --- | ---: | ---: |
| Shop, closed trips | 4221 | 12% |
| Solo activity | 1362 | 4% |
| Other activities | 463 | 1% |
| Rest | 96 | 0.3% |
| Dead, until homepoint | 66 | 0.2% |
| Left (idle, bag walk, zone lines, unclosed trips) | 29764 | 83% |

354 of those 1018 still had a shop open when the log was read, so 4221 h is a floor. Across every bot, 14492 shop trips closed: median 1200 s, 90th percentile 1201 s, mean 1057 s, sum 4256 h. 12502 of the stops were `too long` and 1990 were `no path`. 387 trips were still open.

Rest, every bot: 8760 `rests (mp`, 8686 paired, median 51 s, 90th percentile 72 s, sum 114 h. 8664 stands were `full`, 16 `leader`, 6 `fight`.

Deaths 4284, homepoints 4282. The dead column is about a minute each, the homepoint delay. `stops solo: no starting area` 2121. Zone-loop lines that were not `none`: 1.

Sample of four bots per level, the longest online spans. Minutes. `bag` is 1 when `stuck going to bag` was logged. `up` is how many `reached level` lines fell inside the window.

| Lv | Bot | On | Shop | Solo | Other | Rest | Dead | Left | Bag | Up |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | Titinamu | 2178 | 0 | 0 | 0 | 0 | 0 | 2178 | 0 | 0 |
| 1 | Zink | 2178 | 49 | 946 | 133 | 0 | 0 | 1051 | 1 | 0 |
| 1 | Ganegane | 2178 | 0 | 0 | 0 | 0 | 0 | 2178 | 0 | 0 |
| 1 | Tiyotiyo | 2178 | 0 | 0 | 0 | 0 | 0 | 2178 | 0 | 0 |
| 2 | Fatira | 2181 | 0 | 26 | 3 | 1 | 3 | 2148 | 0 | 1 |
| 2 | Mirissa | 2179 | 412 | 53 | 0 | 2 | 4 | 1708 | 0 | 1 |
| 2 | Rhuuna | 2170 | 38 | 27 | 0 | 1 | 1 | 2103 | 0 | 1 |
| 2 | Fufujiru | 2170 | 0 | 55 | 6 | 1 | 1 | 2107 | 1 | 1 |
| 3 | Kokoliru | 2181 | 120 | 359 | 95 | 2 | 1 | 1605 | 1 | 2 |
| 3 | Adanne | 2181 | 4 | 25 | 0 | 3 | 2 | 2147 | 1 | 2 |
| 3 | Yalini | 2180 | 0 | 23 | 1 | 4 | 2 | 2151 | 0 | 2 |
| 3 | Gobbagibbi | 2179 | 414 | 32 | 21 | 1 | 6 | 1705 | 0 | 1 |
| 4 | Raluni | 2172 | 520 | 36 | 7 | 3 | 4 | 1601 | 1 | 3 |
| 4 | Genore | 2171 | 469 | 76 | 0 | 10 | 2 | 1615 | 1 | 3 |
| 4 | Papapo | 2171 | 387 | 52 | 14 | 7 | 6 | 1705 | 1 | 2 |
| 4 | Marri | 2171 | 484 | 31 | 0 | 5 | 3 | 1648 | 1 | 3 |
| 5 | Kagkor | 2181 | 39 | 896 | 134 | 6 | 0 | 1107 | 1 | 4 |
| 5 | Dunden | 2179 | 478 | 68 | 0 | 8 | 2 | 1622 | 1 | 3 |
| 5 | Moneliot | 2178 | 370 | 78 | 0 | 14 | 7 | 1708 | 1 | 3 |
| 5 | Kukuzoru | 2178 | 473 | 94 | 7 | 5 | 4 | 1594 | 1 | 4 |
| 6 | Percival | 2181 | 0 | 52 | 0 | 14 | 2 | 2113 | 1 | 4 |
| 6 | Fatah | 2179 | 446 | 74 | 2 | 7 | 4 | 1646 | 1 | 4 |
| 6 | Kakamato | 2178 | 81 | 91 | 40 | 11 | 23 | 1933 | 1 | 5 |
| 6 | Hugh | 2178 | 298 | 85 | 0 | 16 | 18 | 1762 | 1 | 5 |
| 7 | Tataru | 2176 | 245 | 125 | 62 | 15 | 11 | 1717 | 1 | 6 |
| 7 | Maelyn | 2175 | 452 | 91 | 4 | 12 | 5 | 1611 | 1 | 6 |
| 7 | Vauquelin | 2170 | 344 | 82 | 7 | 21 | 6 | 1710 | 1 | 6 |
| 7 | Yayaberi | 2169 | 148 | 152 | 7 | 20 | 8 | 1834 | 0 | 6 |
| 8 | Asmeh | 2162 | 661 | 345 | 160 | 34 | 17 | 945 | 0 | 7 |
| 8 | Sanova | 2162 | 473 | 98 | 21 | 15 | 1 | 1553 | 1 | 7 |
| 8 | Werg | 2162 | 385 | 102 | 8 | 15 | 2 | 1650 | 1 | 7 |
| 8 | Kakapoka | 2155 | 140 | 162 | 7 | 34 | 12 | 1800 | 0 | 7 |
| 9 | Ninibe | 2177 | 1164 | 377 | 8 | 28 | 15 | 585 | 1 | 8 |
| 9 | Vulk | 2171 | 637 | 190 | 4 | 21 | 1 | 1318 | 1 | 8 |
| 9 | Slab | 2164 | 440 | 169 | 7 | 12 | 1 | 1534 | 1 | 8 |
| 9 | Zug | 2163 | 480 | 123 | 19 | 23 | 1 | 1517 | 1 | 8 |

687 of the 1018 logged `stuck going to bag` (2044 lines, 718 distinct names in the whole log).

Biggest sinks, in order:

1. The Gobbiebag walk, then the idle stand outside a starting area. Most of the "Left" column.
2. Shopping. Closed trips sit on the 20 minute cap. Secondary to the idle.
3. Solo sessions ended by death or `no starting area` once the bot is already out of the starter zone.

Not the sink: rest, fishing, crafting, zone loops, camp-to-camp prey moves. Camps and `REST_*` were left alone.

## Stuck patterns

Fame rank starts at 1 when the points are 0 (`bot_bags.cpp:137`). Gobbiebag Part I's fame requirement is 1, so a fresh character qualifies. `onBags` then arms a route labelled `bag` (`bot_bags.cpp:595`). `closedTrip` (`bot_route.cpp:637`) does not treat `bag` as closed, and `moveFreeLabel` (`bots.h:1625`) does not list it, so a stall takes the instant hop in `doFallback` (`bot_route.cpp:3715`, logged at `bot_route.cpp:3781`). The hop lands in a field. `SOLO_ACTIVE` only counts a starting area, so `active` is false, and the idle stand (`bot_ai.cpp:17241`) returns. Nothing raised `toStarter` again. 718 bots hit the stall line. The fixed point in the tomb is the same for all of them.

Percival, Sandoria. `diary: reached level 3` at 01:09:04, `reached level 4` at 01:18:49. Then:

```
[11/30/26 01:25:22:523] bots: Percival stuck going to bag in King Ranperres Tomb at 250.6,3.2,340.2 (guardWalk:649)
[11/30/26 01:35:44:781] bots: Percival opens Door:Muckvix's Junk Shop in Lower Jeuno (holdDoor:11828)
```

The next diary level is `reached level 5` at 12:45:59 on Dec 1, then `reached level 6` at 12:58:03. About 35 hours between the door and the next level. Those two later lines are on the running server, which does not have this patch. In the table he is level 6 because of them. 52 minutes of solo, 2113 minutes left over.

After a death the starter walk does start (`walks toward ... to level`). The bag route replaces it. If the walk back is then tried from Jeuno, `runSolo` stops it with `no starting area` (`bot_ai.cpp:7814`). Kokoliru is that loop: bag stall, 359 minutes of solo, 1605 minutes left over, two level-ups in 36 hours. 2121 `no starting area` stops in the window.

A bot under `SOLO_BELOW` who is already outside a starting area, with the flag clear, never got it set again. That is the freeze for the ones who do not even log the tomb line (Titinamu, Ganegane, Tiyotiyo: a diary across the whole window and no timed activity).

Shopping is the other clock. `kShopCap` is 20 minutes (`bot_shop.cpp:67`). `stops shopping: too long` is `bot_shop.cpp:2169`. The median closed trip is that cap.

Not fixed, and outside this band: a level 10 death loop in Ghelsba Outpost. The party floor is `max(SOLO_BELOW, 10)`, so level 10 is no longer in the solo rule this job is about. The door cutscene that goes quiet after `opens Door:Muckvix's Junk Shop` is a consequence of the level 1–9 bag walk. Under the band that walk does not start.

## What changed

Plain bug fix, always on. Not `SOLO_FOCUS`.

- Under the solo band, `onBags` does not start Gobbiebag and drops a trip already in progress (`bot_bags.cpp`, the gate before the cohort check). A zone change already in flight is left alone only when a bag route is actually set. The log line, once, is `bots: NAME leaves the bag quest until level N`.
- The band is the party floor: `SOLO_BELOW`, and never under 10. `SOLO_BELOW` 0 leaves it off (`bots.h`, `soloBandLevel`).
- A bot under `SOLO_BELOW` (the level the starter walk itself accepts), outside a starting area, not in a party, not with a player, not on a mission, and not waiting on the weapon buy, gets `toStarter` set again (`bot_module.cpp:1995`). A failed-walk hold still keeps the flag down for its window. A weapon buy (`armGear`) still sets the flag itself when the piece is in hand.
- Outside a starting area, a focus or a prey spot does not count as owning that tick (`bot_module.cpp:2059`). A mob already on the bot still pauses the walk. While the walk is the trip, `think` does not pull a new mob or replace the path (`bot_ai.cpp`, `walkHome`).

`SOLO_FOCUS`, default false, read with `settingOr`. The manager turns it on for the test server. While it is on, under the same band, the bot does not roll farm, gather, fish, craft, seeking, bazaar, or auction, does not start a vendor sell, does not take the bazaar-sell preference, and does not buy scrolls, ammo, or armour. A missing weapon is still bought, including the small-purse weapon. `settings/bots.lua` was not edited. The key is in `settings/bots.lua.example`.

No exp or level grants. No new teleport. The existing fallback hop is what was stranding them. Higher-level bag trips still use it. Real players and a real player's party are unchanged: the new flag is not raised in a party or while `withPlayer` is set.

## What to turn on

`SOLO_FOCUS = true` on the test server. The Gobbiebag defer and the walk home are already on and are not that switch.

## What could not be verified

The patch was not installed and the client was not launched. Nothing here was watched on a live bot. Fighting versus standing at a camp with no target cannot be read from this log. Shop and solo minutes exclude trips that never logged a stop. Percival's level 5 and 6 on the afternoon of Dec 1 happened on the server as it is running now.

## Self-review

Bugbot, uncommitted diff: no bugs.

The bot-reviewer checklist found three problems. All three were fixed. `bot_ai.cpp`, `bot_bags.cpp`, `bot_module.cpp`, and `bot_shop.cpp` compiled again with no `error:` lines, and `xi_map` linked.

- A focus set by a swing in the field made `soloOwns` skip the walk on every later tick, and `think` then hunted again and replaced the path. The focus now counts only inside a starting area, and `think` does not hunt while the walk home is the trip. A mob that is already on the bot is still fought.
- `SOLO_FOCUS` did not cover `shopSmallPurse`, which buys a scroll or armour once a weapon is held and returns out of `think` before the other gates. That call is skipped under the focus once the weapon is ready.
- Returning true from `onBags` for a lone `bagSeek` during a zone change ended `think` on every zone line. Only an in-flight bag route still does that.

Also checked, and left as they were: each new helper has its own `tickMemo` tag, `SOLO_FOCUS` uses `settingOr(..., false)`, `PAI` is tested before `isDead`, the bag clear does not leave a party, and the flag is not raised for a bot in a party or with a player. No local named `stand`, no `optional` compared with `nullptr`.

## Lines to watch after install

Should appear when a bot under the band is already on a bag trip: `bots: NAME leaves the bag quest until level 10`.

Should continue: `walks toward ZONE to level`, `takes up solo (starting area)`, `diary: reached level N`.

Should drop for bots under 10: `stuck going to bag`, `walk fallback instant` into or out of King Ranperre's Tomb, `waits for Bluffnix`, `opens Door:Muckvix's Junk Shop`.

With `SOLO_FOCUS` on: fewer `goes shopping`, `stops shopping: too long`, `takes up gather`, and `takes up farm` under level 10. A weapon buy can still log.

`bots: free bots:` should show solo up and idle down after the next restart. It will not move until this build is installed.
