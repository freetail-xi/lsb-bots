# Job BQ notes

Mysteries of Beadeaux I and II, so a key bot can hold the two key items the Qulun Dome door checks before Magicite's Aurastone. The Silver Bell is already Aldo's Magicite step. This tree was not compiled. The client was not launched. `settings/bots.lua` was not edited.

`MISSION_BEADEAUX` defaults to false (`settings/bots.lua.example:176`, `bots.h:394-399`). It is on only when `MISSIONS` is also on. The steps sit in the rank-6 chains, so they are walked only when `MISSION_TO_RANK6` is on as well.

## What the door actually takes

`scripts/zones/Qulun_Dome/npcs/_440.lua:12-20`. The door at (60, 24, -2) messages and returns unless the player holds the Silver Bell (45), the Coruscant Rosary (46), and the Black Matinee Necklace (47). `_441.lua:16-20` is the same check from the other side. Nothing in this job clicks the door. Once the rosary and the necklace are held, the existing Aurastone `travel()` is still the path.

A search of `addKeyItem` and `giveKeyItem` for those three names finds only the files below. `tools/build_missions.py:893-910` fails the build if that set changes.

## Silver Bell (key item 45)

Not a Beadeaux quest. Aldo's Magicite cutscene 152 gives it if it is missing, in the same finish that advances the status to the stone steps.

- San d'Oria: `scripts/missions/sandoria/4_1_Magicite.lua:147-148`. Status must be 2 (`:129`). The finish sets status 3.
- Bastok: `scripts/missions/bastok/4_1_Magicite.lua:143-144`. Status must be 1 (`:125`). The finish sets status 2.
- Windurst: `scripts/missions/windurst/4_1_Magicite.lua:136-137`. Status must be 2. The finish sets status 3.

No script deletes it. By the time the Aurastone fact is current, the bell is already held. The accept step still requires it (`needKi` 45). If it is missing, the quests cannot start and the old Qulun line remains.

## Mysteries of Beadeaux I and II

Jeuno quest log 3 (`scripts/globals/log_ids.lua:37-41`). Quest 31 and 32 (`scripts/globals/quests.lua:354-355`). Sattal-Mansal, Lower Jeuno, npc `17780750` at (41.154, 3.899, -53.971) (`data/zones/lower_jeuno/npcs.yaml:238-241`).

No fame, rank, or level check. The only prerequisite is the Silver Bell (`scripts/quests/jeuno/Mysteries_of_Beadeaux_I.lua:16-17`). The finish of cutscene 89 does not read the option. The runner sends 0. That finish calls `quest:begin` and `addQuest` for quest 32 (`:32-35`). Quest II has no accept of its own (`Mysteries_of_Beadeaux_II.lua:14-18`).

The five facts are generated (`tools/build_missions.py:1158-1170`) and sit in each nation's rank-6 chain after the orastone and before the aurastone (`bot_mission.cpp:195-196`, `:219-220`, `:246-247`). Optistone and orastone stay first, so the quests start only once those two stones are held. Each fact also lacks the Aurastone (`lackKi2`), so none of them is ready once that stone is held. The same order is the fact index, which is what `pickActor` treats as earlier.

| Step | Kind | Ready when | What the client sends |
| --- | --- | --- | --- |
| Accept | Npc, cs 89, gate 8 | Quest 31 available, Silver Bell held, rosary missing, Magicite at the stone status | Talk. Option 0. `Mysteries_of_Beadeaux_I.lua:24-35` |
| Quadav Charm | Nm, gate 9 | Quest 31 accepted, charm not held, rosary missing | Camp De'Vyu Headhunter. The existing combat |
| Augury shell | Nm, gate 10 | Quest 32 accepted, shell not held, necklace missing | Camp Go'Bhu Gascon |
| Charm trade | Npc, cs 91, gate 9 | Quest 31 accepted, charm held, rosary missing | Trade one Quadav Charm. Option 0. `:50-73` |
| Shell trade | Npc, cs 92, gate 10 | Quest 32 accepted, shell held, necklace missing | Trade one Quadav Augury Shell. Option 0. `Mysteries_of_Beadeaux_II.lua:25-45` |

Gate 8, 9, and 10 are quest-log checks in `gateOpen` (`bot_mission.cpp:504-509`). They are false unless `missionBeadeauxOn()`. Status 0 is available, 1 is accepted (`charutils::getQuestStatus`, `src/map/utils/charutils.cpp:6270-6275`). The two camps come before either trade, so a party that holds neither item stays in Beadeaux for both kills. A character who already holds one item skips that camp (`holding` makes an Nm fact unready) and still does the other.

The trade handlers give the key item as the event starts and complete the quest when it ends. They do not read the option. Cs 91 completes quest 31 and prints the rosary (`Mysteries_of_Beadeaux_I.lua:70-72`). Cs 92 completes quest 32 and prints the necklace (`Mysteries_of_Beadeaux_II.lua:42-44`).

Sandy and Windurst use Magicite status 3. Bastok uses status 2. That is the status Aldo's finish just set.

## Items, the player way

Nothing is granted. No shop row sells either item.

**Quadav Charm 495.** Rare, exclusive, not sellable, not deliverable, not on the auction house (`sql/item_basic.sql:514`). Stack size 1. The only drop is De'Vyu Headhunter (`data/zones/beadeaux/mobs.yaml:477-485`). `always` is 100% (`data/enums/drop_rate.yaml:15`), plus three `very_common` rolls of the same item. Notorious, spawn `17379601`, region `s_269`, level 45, respawn 300 seconds (`mobs.yaml:446-473` and `:2636-2638`). No placeholder. The camp is the region centroid (29.104, -3.061, -121.603), the same way the older NM camps are chosen. The party lots 495 while this switch is on, quest 31 is accepted, and that character still lacks the rosary (`bot_mission.cpp:848`, `:881`). A bot that already has a lot on one copy passes the other slots of that item, and a bot that has not lotted yet leaves a slot someone else has lotted while another copy is still open (`bot_mission.cpp:966-982`). Exclusive means one per character, so the party kills until each member who still needs one is holding it.

**Quadav Augury Shell 494.** Rare, not deliverable, not on the auction house, not exclusive (`sql/item_basic.sql:513`). Stack size 1. The only drop is Go'Bhu Gascon (`mobs.yaml:781-789`), the same `always` plus three `very_common` rolls. Notorious, spawn `17379551`, region `nw_219`, level 41-42, respawn 300 (`mobs.yaml:750-777` and `:2436-2438`). Camp (-205.068, -3.095, 144.070). Lotted the same way, while quest 32 is accepted and the necklace is still missing.

`scripts/quests/otherAreas/The_Rescue.lua:81` takes a Quadav Charm. That quest does not give a door key item, and it is not walked. The charm from De'Vyu is traded to Sattal-Mansal.

## Looked at, and not walked

**The Talekeeper's Truth** (`scripts/quests/bastok/WAR_AF2_The_Talekeepers_Truth.lua`). Bastok quest 55. It does not grant any of the three key items. It needs The Doorman completed, main job Warrior, and level at least `AF2_QUEST_LEVEL` (50, `settings/default/main.lua:235`) (`:24-29`). The trades are a Mottled Quadav Egg and a Parasite Skin to Deidogg (`:80-90`). The pop is Ni'Ghu Nestfender in Palborough (`:134-141`). The reward is Fighter's Calligae (`:14-19`).

**Beadeaux Smog** (`scripts/quests/bastok/Beadeaux_Smog.lua`). Bastok fame 4 (`:23`). The key item it gives is Corrupted Dirt (`:51`), then a Chakram (`:71`). Not a door key.

**Bastok 3-1** already walks Beadeaux for Copper Quadav. That mission does not give these key items.

## When it runs

A character whose next fact would be the Aurastone, who lacks the rosary or the necklace, and who does not already hold the Aurastone, gets these facts first. The first time the party is actually on one of them, each member who still needs one logs once: `bots: <name> starts the Beadeaux quests (missing <items>)` (`bot_mission.cpp:4949-4974`, called at `:5113` and `:5157`). The flag is on the bot, so a rebuilt trip does not print it again. The names are Silver Bell, Coruscant Rosary, and Black Matinee Necklace, and only the ones that character does not hold. After both reward key items are held, those facts are not ready and the Aurastone fact is current again. A character who already holds the Aurastone does not see these facts.

Quest bits and the charm and shell counts change without the mission status changing, so those four values are part of the `nextFact` cache key. The answer is still kept for `MISSION_CHECK_SECONDS` (`bot_mission.cpp:779-831`). An open cutscene is still finished before the next lookup, which is the existing event return in `bot_ai.cpp`.

The party is the existing one: same cohort (Keystone, Yamato, or Famiglia) and the same nation (`collectPeers`). A fight is the party leader. A talk is one character at a time, the leader if they are still on that step, otherwise the lowest id, which is how each character accepts and trades for themselves. Members follow with the existing follow. Real players still pause a trip when they are in the party.

A real player within 6 yalms of Sattal-Mansal uses the existing wait (`bot_mission.cpp:2417`). A real player within 6 yalms of a camp, or a claim from outside the party, clears the target and walks off (`bot_mission.cpp:3121-3133`), and logs `bots: <name> mission yields camp` once. Movement is the existing `goTo`. Zone lines are used when `MOVE_MISSIONS` is on.

## Key off

`MISSION_BEADEAUX` false, or `MISSIONS` false: gates 8-10 are not open (`bot_mission.cpp:504-509`), so the new facts are never ready. The Aurastone fact is current, and `walkNpc` logs `bots: <name> mission blocked: Qulun Dome door (needs Beadeaux quests)`, drops the trip, and waits an hour (`bot_mission.cpp:2517-2522`). That line is unchanged. The charm and the shell are not mission lots (`bot_mission.cpp:848`). With the switch on but the Silver Bell missing, the accept is not ready either, and the same line is what remains.

## Not confirmed

- The manager has not compiled this tree, and the client was not launched. `travel()`, the trade packet, and a zone-in were not executed.
- The NM camp is the region polygon's centroid. `Spawn()` picks a point inside the region, which can differ.
- An invisible character cannot trade. That is existing behaviour, and it applies to Sattal-Mansal.
- Whether `travel()` from Beadeaux back to Jeuno, and from Jeuno on to Qulun Dome, is the same path the older mission steps already use. No new route was added.
- A character who already holds the rosary without quest 32 ever having been flagged cannot accept quest II. The current script flags both in cutscene 89. That split was not given a second path.
- The registration of the party lot assumes the treasure pool is the one the older mission lots already use.

## Review fixes

- `tools/build_missions.py` bead steps: fixed. Each of the five facts has `lackKi2` set to the Aurastone, and `bot_mission_data.h` was regenerated. `ready()` already rejects a fact when that key item is held.
- `bot_mission.cpp` `shortOf`: fixed. Gates 8-10 are skipped unless `gateOpen`, so a charm or a shell is lotted only while that quest is accepted.
- `bot_mission.cpp` `lotMission`: fixed. After a bot has a real lot on an item, it passes the other slots of that item when one more copy covers what it still needs. A bot that has not lotted yet leaves a slot someone else already lotted while another copy is still open, so two members do not both spend their one lot on the same slot.
- `bot_mission.cpp` `nextFact`: fixed. The `MISSION_CHECK_SECONDS` cache stays on. The key also includes the two Beadeaux quest statuses and the charm and shell counts.
- `bots.h` and `settings/bots.lua.example`: fixed by listing `MISSION_TO_RANK6` in both comments. `missionBeadeauxOn()` still requires only `MISSIONS`. The steps are already left out of the chain when rank 6 is off.
- `JOB_BQ_TEST.json`: fixed. The yields-camp step is before the charm and shell steps. The start line is stored on the bot, so dropping the trip does not print it again.
