# Job SE notes

`bots.SEA` defaults to false, and `seaOn()` is false unless `ALLIANCE` is also on. `SKY` and `SEA` are independent. With `SEA` off, a bot in Sky follows, fights, trades, and homepoints as Job SK left it. The census line is the one string that always names both.

This tree was not compiled. The manager compiles it.

## What changed

`settings/bots.lua.example:125` still has `SKY = false`. `settings/bots.lua.example:126` adds `SEA = false` on the next line and removes SK's "Sea later" comment. `settings/bots.lua` was not edited.

`bots.h:73` `skyOn()` is unchanged: `ALLIANCE` and `bots.SKY`. `bots.h:79` `seaOn()` is the same for `bots.SEA`. `bots.h:447-450` renames the four per-bot fields (see the table below).

`bot_ai.cpp`

- `132-152` `skyZone` is still Hall of the Gods, Ru'Aun Gardens, and The Shrine of Ru'Avitau. `seaZone` is Al'Taieu, Grand Palace of Hu'Xzoi, and The Garden of Ru'Hmet. `eventZoneOn(zone)` is Sky when `SKY` is on, or Sea when `SEA` is on. `eventZone` is either family, switch or not.
- `155-167` `virtueMob` is Absolute Virtue or Jailer of Love, script name or packet name.
- `199` a Talk is not sent when `blockPincerstone` or `blockSeaClick` says so.
- `248` `finishEvent` still sets `EndPara` to 0. The same packet ends a Sea scene.
- `402-406` and `497-499` in Sky or Sea, with a real alliance member, `combatTarget` still drops focus orders and the bot leader's pick. The existing aggro scan still runs. In a Sea zone that scan skips Absolute Virtue and Jailer of Love.
- `606-625` `follow` clears the homepoint hold once the follow target is in the same zone, refuses a zone change into Sky or Sea when it must, and otherwise calls the existing `travel`. The 50-yalm warp (`85`, `631`) still only runs when both are already in the same zone. That is how a bot reaches a leader who took a Hu'Xzoi or Ru'Hmet floor teleporter.
- `2490-2499` a gather trade in an allowed event zone is not sent to an NPC named `???` or `qm*`. In Sky the stop reason is still `a god spawn`.
- `3396-3445` census line `bots: events: sky follows N engages N waits N; sea follows N engages N waits N`, same timer as before. `think` calls it at `5940`. It logs only while `ALLIANCE` is on.
- `4407` `lookAlliance` is still the one alliance walk. While this bot is in an allowed event zone, that walk keeps the mob a real member is engaged on.
- `4512-4578` one wait-outside rule and one follow log, for whichever family the destination is.
- `4615-4650` Sea clicks that stay the player's.
- `5731-5735` `travel` uses the same gate, so a camp or bazaar zone change hits it.
- `6152-6156` sets the homepoint hold when the raise wait ends in an allowed event zone. The raise wait and the raise menu are unchanged.
- `6665-6688` the bot's target in an allowed event zone is only that mob. A self-defence target that is Absolute Virtue or Jailer of Love is dropped unless the walk already chose it.
- `6967-6977` that drop disengages and follows the follow target.

## Refactor from SK

| SK | SE |
| --- | --- |
| `skyOn()` | kept. `seaOn()` is the Sea switch |
| `skyZone` | kept. `seaZone`, `eventZone`, `eventZoneOn` |
| `refuseSky` | `refuseEvent` |
| `noteSkyFollow` | `noteEventFollow` |
| `skyClaims` | `eventClaims` |
| `skyCensus` | `eventCensus` |
| `SkyScope`, `gSkyBot`, `gSkyTick` | `EventScope`, `gEventBot`, `gEventTick` |
| `AllianceLook.skyMob`, `skyWith` | `eventMob`, `eventWith` |
| `SkyHit` | `EventHit` |
| `skyHold`, `skyFollowZone`, `skyWaitZone`, `skyNotedMob` | `eventHold`, `eventFollowZone`, `eventWaitZone`, `eventNotedMob` |
| `gSkyFollows`, `gSkyEngages`, `gSkyWaits` | kept, plus `gSeaFollows`, `gSeaEngages`, `gSeaWaits` |
| `blockPincerstone` | kept, Sky only |

`blockPincerstone` (`4582`) is still Ru'Aun and still requires `skyOn()`. It was not folded into the Sea click check.

## How each refusal is met

Zones. Al'Taieu is 33, Grand Palace of Hu'Xzoi is 34, The Garden of Ru'Hmet is 35 (`data/enums/zone.yaml` 44-46). The C++ names are `Altaieu`, `GrandPalaceOfHuxzoi`, and `TheGardenOfRuhmet` (`src/map/utils/zoneutils.cpp` 1339-1342). Sky's ids are unchanged (`data/enums/zone.yaml` 262, 141, 189).

Where it applies. `lookAlliance` (`4392`) is the same walk as Job AL and Job SK. A bot party leader's follow target is still `company.mainLeader`. Everyone else still follows `leaderOf`. The gate uses that follow target's zone.

Getting in. `follow` still calls `travel` (`627`) when the leader is in another zone. Al'Taieu, Hu'Xzoi, and Ru'Hmet only repair a (0, 0, 0) position on zone-in (`scripts/zones/AlTaieu/Zone.lua` 14-25, `scripts/zones/Grand_Palace_of_HuXzoi/Zone.lua` 28-39, `scripts/zones/The_Garden_of_RuHmet/Zone.lua` 121-132). No new path is built. The crag dimensional portals are not clicked. Entry is `travel`, the same way Ru'Aun is entered.

With `ALLIANCE` on, the destination's switch off, and a real player in the alliance, `refuseEvent` (`4534-4556`) does not call `travel`. The path is cleared and the bot stays where it is. Sky still logs `bots: <name> waits outside <zone> (SKY off)`. Sea logs `bots: <name> waits outside <zone> (SEA off)`. Each is once per destination zone. An all-bot alliance is not held: `look.player` is false.

No Virtue trade, and no other ??? trade. The only item-trade packet in this module is the gather trade (`2504`). In an allowed event zone, a target whose script or packet name is `???` or starts with `qm` does not get it (`2490-2499`). Jailer of Love is `qm_jailer_of_love`, and its trade is the Fourth, Fifth, and Sixth Virtue (`scripts/zones/AlTaieu/npcs/qm_jailer_of_love.lua` 12-23). The other Al'Taieu, Hu'Xzoi, and Ru'Hmet `qm*` NPCs use the same name check. In Sky the stop text is still `a god spawn`.

No Limbus vortex, Auroral Updraft, or Al'Taieu Dimensional Portal click. `blockSeaClick` (`4615`) drops a Talk whose script or packet name is one of those, and only while `SEA` is on and the bot is in a Sea zone. The vortex trigger is empty (`scripts/zones/AlTaieu/npcs/Swirling_Vortex.lua` 11-24). The updraft and the three portals are optional cutscenes that `setPos` only when the option is 1 (`scripts/zones/AlTaieu/npcs/Auroral_Updraft.lua` 10-24, `scripts/zones/AlTaieu/npcs/Dimensional_Portal.lua` 10-24). `holdDoor` skips the same NPCs (`5675`), so a closed door on that list is not the door it clicks.

No Ru'Hmet Dawn door and no Brand door. Those are trigger areas, not a client click. Area 1 starts event 101 on CoP Dawn, and area 2 starts event 156 when the character has both brands (`scripts/zones/The_Garden_of_RuHmet/Zone.lua` 11-12 and 181-199). `onEventFinish` moves to Empyreal Paradox only for event 101 option 1 (`219-221`). Option 0 does not. The door entity on the Brand cuboid is `_iz1` (`data/zones/the_garden_of_ruhmet/npcs.yaml` 625-634). It has no `onTrigger`, so `holdDoor` would otherwise Talk to it. `blockSeaClick` drops that Talk, and any Talk to an NPC standing in either cuboid. `Warp_1F` sits on the Dawn cuboid (`613-623`) and is `cutscene_only`, so `holdDoor` already ignores it. Walking into either area can still start the scene. `think` ends a non-entry event with `finishEvent` (`6198-6200`).

Floor teleporters. Hu'Xzoi areas start an optional cutscene and the finish only clears a local var (`scripts/zones/Grand_Palace_of_HuXzoi/Zone.lua` 49-71). Ru'Hmet's floor areas do the same (`scripts/zones/The_Garden_of_RuHmet/Zone.lua` 135-202 and 219-224). The bot does not play them. Once the leader is in the same zone, the existing 50-yalm warp (`631`) catches up. A scene that starts anyway is ended with option 0 (`248`).

Absolute Virtue. Jailer of Love's death has a 25 percent chance to spawn Absolute Virtue and claim the highest stored enmity (`scripts/zones/AlTaieu/mobs/Jailer_of_Love.lua` 321-361). The alliance walk is the only way onto either mob: a real member must be engaged, and the claim must already sit in the alliance (`4407`, the same `started` test as SK). The aggro scan skips both names in a Sea zone (`497-499`). If the target is still one of them and the walk did not choose it, `think` drops it (`6686-6688`), sends AttackOff, and `follow`s the follow target (`6967-6977`). A real member already fighting it stays the target. Sky's self-defence scan is unchanged: the name check runs only when `seaZone` is true.

Movement and death. Followers stay on `follow` / `moveToward`. The homepoint hold is one flag for both families (`6152-6156`). It blocks a later `travel` into a zone whose switch is on (`4521`) until `follow` sees the follow target in the bot's zone (`606-609`). With `SEA` off that hold does not block Sea, because `eventZoneOn` is false there. Sea is then the wait-outside rule when a real player is in the alliance.

Logs. `bots: <name> follows <leader> into <zone>` (`4577`), `bots: <name> engages <mob> with <player>` (`6678`), the two wait lines (`4549`, `4553`), and `bots: events: sky follows N engages N waits N; sea follows N engages N waits N` (`3438`). Character names, plus the mob and zone names those lines already used.

Tick cost. One `partyList` walk per bot per think, and only while `ALLIANCE` is on and this bot is in an alliance. A later `follow` or `travel` in that think uses the cached look. The bot's own zone is classified once on that walk. No new zone-wide NPC or character scan. The aggro scan is the one SK already runs.

## What this could not confirm

Option 0 is what those optional scenes store as the usual accept (`src/map/lua/lua_base_entity.cpp` 1307-1308 and 1393-1397). `finishEvent` sends `Mode` End, not UpdatePending, so the accept lock does not run (`src/map/packets/c2s/0x05b_eventend.cpp` 47-64). Hu'Xzoi's floor finish does not `setPos`. Ru'Hmet's floor finish does not `setPos`. Al'Taieu's updraft and portals `setPos` only for option 1. Dawn's event 101 `setPos` only for option 1. Brand's events 156 and 183 have no `setPos` in that finish. A client-side teleport inside the cutscene was not watched. Same limit SK recorded for Ru'Aun.

`GetBattleTarget` on the player is how "engaged" is read. A mob that is hitting a real member who has not engaged yet is not visible without a zone scan.

Party members that are not on this map process are not in the walk. Same limit as Job AL and Job SK.

Jailer of Love's pets, and Absolute Virtue's elementals, are not named in the skip. A bot may still self-defence those. The two named mobs are the ones the death script claims from.

## Key off

`ALLIANCE` off, whatever `SKY` and `SEA` are: `skyOn()` and `seaOn()` are both false, so `eventZoneOn` is false. `lookAlliance` returns before `partyList`. `refuseEvent` allows the zone change. No pincerstone check, no Sea click check, no ??? trade check, no fight filter, and no homepoint hold. An alliance invite is still rewritten, as in Job AL.

`ALLIANCE` on, `SKY` off, `SEA` off: follow, camp, pull, and combat stay as Job AL left them, except a bot whose alliance still has a real player does not `travel` into the three Sky zones or the three Sea zones. The wait log names which switch is off. A bot already inside is not ejected. In a Sea zone, Absolute Virtue and Jailer of Love are still not engaged.

`ALLIANCE` on, `SKY` on, `SEA` off: Sky is the SK path. The pincerstone rule, the god-??? trade, the Sky fight filter, the Sky self-defence scan, and the Sky homepoint hold are unchanged. Sea is the wait-outside path above. The census line counts Sky's follows, engages, and waits, and Sea's waits.

`ALLIANCE` on, `SKY` off, `SEA` on: Sea follows, fights, refuses the ??? trade and the Sea clicks, and holds after a homepoint. Sky is the wait-outside path. A Sky mob that aggros is still fought back. The self-defence skip does not run in Sky.

`ALLIANCE` on, `SKY` on, `SEA` on: both families use the one gate. A homepoint in either blocks the next entry into either while that switch is on, until the follow target is in the bot's zone.

Turning either switch off while a party is already inside does not teleport them out. The next zone change into a family whose switch is off is refused while a real player remains in the alliance.

## M1RV

1. `ALLIANCE` on, `SKY` on, `SEA` off. In Jeuno, alliance-invite a bot party. Zone to Ru'Aun. The bots arrive, fight only the player's mob, and leave an outsider's mob alone. No trade goes to a god ???. A pincerstone is not clicked unless you are standing within 3 yalms of that stone. Then zone toward Al'Taieu. The bots do not zone in. The log, once, is `bots: <name> waits outside Al'Taieu (SEA off)`. They do not camp and do not pull.
2. `SEA` on as well. Same invite, then zone to Al'Taieu, and if you continue, Hu'Xzoi and Ru'Hmet. The bots arrive on the leader. The log, once per zone, is `bots: <name> follows <leader> into <zone>`. They do not run back to a camp. Take a floor teleporter. The bots catch up after you arrive. They do not take it on their own. If a scene starts on a bot, it ends in place.
3. Engage a normal mob in Al'Taieu. The bots engage that mob and not another. The log is `bots: <name> engages <mob> with <player>`, once. Disengage. The bots disengage. A mob claimed by a real player who is not in the alliance is left alone.
4. No trade goes to `qm_jailer_of_love` or any other ??? in the three Sea zones. No Talk goes to a Swirling Vortex, an Auroral Updraft, or a Dimensional Portal in Al'Taieu. The Ru'Hmet Dawn area and the Brand door are not clicked. A bot that walks into one ends the scene with option 0 and does not go to Empyreal Paradox.
5. Have Absolute Virtue or Jailer of Love aggro a bot while no real alliance member is engaged on it. The bot does not swing. It disengages and moves back toward its follow target. Engage it yourself. The bots join that fight, and they leave it when you do.
6. `SEA` off again, `SKY` still on. Sky from step 1 still works. The Sea zones are waited outside.
7. `ALLIANCE` off. An alliance invite is still taken as a party invite, as in Job AL. Nothing in this job runs.

## Reviewer change (laptop, 2026-11-26)

The two Absolute Virtue / Jailer of Love guards were not gated on `SEA`: `virtueBack` in `think` (disengage and walk back) and the AV skip in `combatTarget`'s self-defence scan. With every key off, a bot targeting AV would have changed behaviour. Both now also require `seaOn()`. Everything else was already gated.
