# Job SK notes

`bots.SKY` defaults to false, and `skyOn()` is false unless `ALLIANCE` is also on. With both off, follow, travel, combat, and camp are as Job AL left them. With `ALLIANCE` on and `SKY` off, the one added behaviour is that a bot whose alliance still has a real player does not zone into Hall of the Gods, Ru'Aun Gardens, or the Shrine of Ru'Avitau.

This tree was not compiled. The manager compiles it.

## What changed

`settings/bots.lua.example:125` adds `SKY = false` on the line after `ALLIANCE`. `settings/bots.lua.example:126` says Sea is a separate `SEA` key, later. `settings/bots.lua` was not edited.

`bots.h:75` reads it with `settingOr<bool>("bots.SKY", false)` inside `skyOn()`, which also requires `allianceOn()`. `bots.h:442` adds `skyHold`, `skyFollowZone`, `skyWaitZone`, and `skyNotedMob`.

`bot_ai.cpp`

- `132-135` `skyZone` is Hall of the Gods, Ru'Aun Gardens, and The Shrine of Ru'Avitau. The enum names are the yaml keys in pascal case (`HallOfTheGods`, `RuaunGardens`, `TheShrineOfRuavitau`).
- `166-168` a Talk at a Ru'Aun pincerstone is not sent unless the follow target is within 3 yalms of that stone.
- `215` `finishEvent` sets `EndPara` to 0. The packet buffer was already zeroed; this makes option 0 explicit.
- `370-373` in Sky, with a real alliance member, `combatTarget` returns before its zone mob scan. The fight comes from the alliance walk.
- `561-589` `follow` clears `skyHold` once the follow target is in the same zone, refuses a zone change into Sky when it must, and otherwise calls the existing `travel`. The 50-yalm warp (`85`, `593`) still only runs when both are already in the same zone.
- `2453-2459` a gather trade in Sky is not sent to an NPC named `???` or `qm*`.
- `3360-3383` census line `bots: sky: follows {}, engages {}, waits {}`, same timer as the loot census. `think` calls it at `5831`. It logs only while `ALLIANCE` is on.
- `4330-4446` `lookAlliance` is still the one alliance walk. A second call in the same think returns the cached look. While this bot is in Sky and `SKY` is on, that walk also keeps the mob a real member is engaged on.
- `4450-4487` `refuseSky`. `5624` calls it from `travel`, so a camp or bazaar zone change hits the same gate as `follow`.
- `4490-4508` `bots: <name> follows <leader> into <zone>` once per entry.
- `4512-4542` pincerstone rule.
- `6031` the existing raise wait (`kRaiseWait`, 3 minutes, or 60 seconds when nobody nearby can raise) and the raise menu (`6028`) are unchanged. `6044-6046` sets `skyHold` when that wait ends in Sky and the homepoint packet is sent.
- `6557-6564` the bot's target in Sky is only that mob, and `bots: <name> engages <mob> with <player>` is logged once per mob. A null target falls through to the existing `AttackOff`.

## How each rule is met

Zones. Hall of the Gods is 251, Ru'Aun Gardens is 130, The Shrine of Ru'Avitau is 178 (`data/enums/zone.yaml` 262, 141, 189). The C++ names are produced by `snake_to_pascal` (`tools/codegen/common.py` 21-23) because the zone enum's case defaults to pascal (`tools/codegen/enum_codegen.py` 87).

Where it applies. `lookAlliance` (`4330`) is the same walk as Job AL. `company.player` is a real `TYPE_PC` who is not `isPoolChar`. A bot party leader's follow target is still `company.mainLeader` (`6546-6549`). Everyone else still follows `leaderOf`. The Sky gate uses that follow target's zone.

Getting in. `follow` still calls `travel` (`589`) when the leader is in another zone, and `moveToward` when they are close (`605`). Ru'Aun, the Shrine, and the Hall only repair a (0, 0, 0) position on zone-in (`scripts/zones/RuAun_Gardens/Zone.lua` 90-101, `scripts/zones/The_Shrine_of_RuAvitau/Zone.lua` 40-48, `scripts/zones/Hall_of_the_Gods/Zone.lua` 13-18). No new path is built.

With `ALLIANCE` on, `SKY` off, and a real player in the alliance, `refuseSky` (`4470-4486`) does not call `travel` into those three zones. The path is cleared and the bot stays where it is, which is the hold at the line once the leader has already crossed. The log `bots: <name> waits outside <zone> (SKY off)` is once per destination zone (`4481-4485`). An all-bot alliance is not held: `look.player` is false (`4471`).

No pop trade. The only item-trade packet in this module is the gather trade (`2464`). In Sky, with `SKY` on, a target named `???` or `qm*` does not get it (`2453-2459`). Genbu, Seiryu, Byakko, and Suzaku are those `qm` trades (`scripts/zones/RuAun_Gardens/npcs/qm1.lua` 12-18 and the same `onTrade` in `qm2.lua`, `qm3.lua`, `qm4.lua`). Kirin is `qm2` in the Shrine (`scripts/zones/The_Shrine_of_RuAvitau/npcs/qm2.lua` 11-14).

No pincerstone click unless the leader is on it. `holdDoor` never clicks an NPC that has `onTrigger` (`5566`). Pincerstone's script is `onTrigger` only (`scripts/zones/RuAun_Gardens/npcs/Pincerstone.lua` 26-38). `sendAction` still drops a Talk to an NPC named `Pincerstone` unless the follow target is in Ru'Aun and within 3 yalms of that NPC (`4512-4538`). Nothing in this module clicks the Shimmering Circle. Its event has no `setPos` (`scripts/zones/Hall_of_the_Gods/npcs/Shimmering_Circle.lua` 12-21).

Portal scenes. Walking a Ru'Aun or Shrine portal starts an optional cutscene (`scripts/zones/RuAun_Gardens/Zone.lua` 104-259, `scripts/zones/The_Shrine_of_RuAvitau/Zone.lua` 81-86). `think` already ends a non-entry event with `finishEvent` (`6076-6092`). `EndPara` is 0 (`215`). The handler for `Mode` End calls `OnEventFinish` with that option (`src/map/packets/c2s/0x05b_eventend.cpp` 37-64). Ru'Aun's finish only sets `skyShortcut` when event 41's option is not 0 (`scripts/zones/RuAun_Gardens/Zone.lua` 268-271). The Shrine's finish is empty (`scripts/zones/The_Shrine_of_RuAvitau/Zone.lua` 95-96). Neither moves the bot.

Fighting. Inside those zones, with `SKY` on and a real alliance member, the bot's target is the mob chosen on the alliance walk (`6557-6559`). A real member counts only while `IsEngaged()` and their `GetBattleTarget()` is a living mob in this zone (`4383-4391`). `OnDisengage` clears that target (`src/map/entities/battle_entity.cpp` 3577-3581), so the next think drops the mob and the existing `AttackOff` runs. The claim is `m_OwnerID` (`src/map/entities/battle_entity.h` 373). `isSet()` is `ActIndex != 0` (`src/map/entities/entity_id.cpp` 49-52), and `UniqueNo` is the character id the rest of this module already compares (`bot_ai.cpp` combat yield, and `src/map/entities/char_entity.cpp` 2166). A claim whose id is not in this alliance is left alone (`4414-4418`). An unclaimed mob is joined only when its `GetBattleTarget()` is already a real alliance member (`4420-4421`), so the bot does not swing first. A claim the server later writes onto a bot in the alliance (`src/map/utils/battleutils.cpp` 4292-4294) does not drop the fight while a real member is still engaged. The main-party leader's mob wins when they have one (`4429-4436`). Tank, heal, support, and melee are the existing `act` / `fight` path. No new combat code.

Movement. Followers stay on `follow` / `moveToward`. `pull` (`6829`), `autoCamp` (`7024`), and head-out still require `!company.player`, which is Job AL. `campSpot` is empty when the camp zone is not the current zone (`bot_pull.cpp` 1312-1316), so an old camp is not walked in Sky.

Death. The raise menu and `kRaiseWait` are the existing dead branch (`6027-6031`). Homepoint is the existing `HomepointMenu` (`6048`). `skyHold` is set only then, and only in Sky with `SKY` on (`6044-6046`). `refuseSky` will not `travel` back into Sky while it is set (`4458-4464`). It clears when `follow` sees the follow target in the same zone (`569-571`), which is the leader reachable again, including after the player has come to the bot and they are standing together. The next Sky entry is a normal follow.

Logs. Character names only, plus the mob and zone names the lines ask for. `bots: <name> follows <leader> into <zone>` (`4507`), `bots: <name> engages <mob> with <player>` (`6563`), `bots: <name> waits outside <zone> (SKY off)` (`4484`), and `bots: sky: follows N, engages N, waits N` (`3380`).

Tick cost. One `partyList` walk per bot per think, and only while `ALLIANCE` is on and this bot is in an alliance. A later `follow` or `travel` in that think uses the cached look (`4332-4334`). The bot's own zone is classified once on that walk (`4345`). `combatTarget` does not scan the zone while the Sky fight rule applies (`370-373`). No new zone-wide NPC or character scan.

## What this could not confirm

Option 0 is the option those portal scripts store as the cutscene choice (`cs_option = 0` throughout `scripts/zones/RuAun_Gardens/Zone.lua` 104-259, and `scripts/zones/The_Shrine_of_RuAvitau/Zone.lua` 85). The server treats that as the usual accept option for an optional cutscene (`src/map/lua/lua_base_entity.cpp` 1307-1308 and 1393-1397). Accept is `Mode` UpdatePending, which locks the player when the option is in that list (`src/map/packets/c2s/0x05b_eventend.cpp` 49-56). `finishEvent` sends `Mode` End, not UpdatePending, so that lock does not run. Ru'Aun and Shrine `onEventFinish` do not `setPos` for option 0. A real client's skip or a client-side teleport inside the cutscene was not watched. This was not checked per Ru'Aun event id in game.

`GetBattleTarget` on the player is how "engaged" is read. A mob that is hitting a real member who has not engaged yet is not visible without a zone scan, so the bot waits until that player is engaged and the claim or the mob's target is already on the alliance.

Party members that are not on this map process are not in the walk. Same limit as Job AL.

## Key off

`ALLIANCE` off: `skyOn()` is false, `lookAlliance` returns before `partyList`, `refuseSky` allows the zone change, and no pincerstone check, god-trade check, fight filter, or `skyHold` runs. An alliance invite is still rewritten, as in Job AL.

`ALLIANCE` on, `SKY` off: follow, camp, pull, and combat stay as Job AL left them. The exception is `refuseSky`: a bot in an alliance that still has a real player does not `travel` into the three Sky zones, logs the wait once per zone, and does not warp across that zone boundary because the warp only runs after the zones match. A bot already inside is not ejected.

`SKY` on without `ALLIANCE` does nothing, because `skyOn()` requires both.

Turning `SKY` off while a party is already inside does not teleport them out. The next zone change into Sky is refused while a real player remains in the alliance.

## M1RV

1. `ALLIANCE` on, `SKY` off. In Jeuno, alliance-invite a bot party. Zone to Ru'Aun. The bots do not zone in. The log, once, is `bots: <name> waits outside Ru'Aun Gardens (SKY off)`. They do not camp and do not pull. They are not standing on a Genbu ??? and no trade packet goes to it.
2. `SKY` on as well. Same invite in Jeuno, then zone to Ru'Aun (and, if you continue, the Hall and the Shrine). The bots arrive on the leader. The log, once per zone, is `bots: <name> follows <leader> into <zone>`. They do not run back to a camp.
3. Engage a normal mob. The bots engage that mob and not another. The log is `bots: <name> engages <mob> with <player>`, once. Disengage. The bots disengage. A mob claimed by a real player who is not in the alliance is left alone, including while you stand on it.
4. No trade goes to a god ???. A pincerstone is not clicked unless you are standing within 3 yalms of that stone. Walking a blue or yellow portal ends the bot's cutscene in place; the bot does not take the portal by itself and catches up with `follow`.
5. Kill the party in Ru'Aun. They accept a raise if one is offered. Otherwise they wait out the raise timer and homepoint. They do not zone back into Ru'Aun on their own. Zone out to them, or meet them outside, and they follow again. Zoning back into Ru'Aun after that brings them in.
6. `ALLIANCE` off. An alliance invite is still taken as a party invite, as in Job AL. Nothing in this job runs.

## Reviewer change (laptop, 2026-11-26)

In Sky, `combatTarget` used to return nullptr and `think` set `PTarget = company.skyMob`, so with no real member engaged a bot had no target at all, and a Sky mob that aggroed a bot party was never fought back. Now inside Sky `combatTarget` drops focus orders and the bot leader's pick (no new fights), but keeps its existing aggro scan (a mob within `kThreatRange` whose battle target is in this party). `think` uses `company.skyMob` when there is one, and otherwise that self-defence pick.
