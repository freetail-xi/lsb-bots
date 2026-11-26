# Job EG2 notes

One endgame farm party (up to three) for the test server. It is off unless `bots.EG_FARM` is true. Nothing here was compiled; this tree cannot build the server. `settings/bots.lua` was not edited. No commit.

## Settings

In `settings/bots.lua.example` only (lines 132–134):

| Key | Default | Meaning |
| --- | --- | --- |
| `bots.EG_FARM` | false | Master switch. Read with `settingOr` in `bot_eg.cpp` line 121. |
| `bots.EG_PARTIES` | 1 | How many farm parties. 0 forms none. Above 3 is clamped to 3 (`bot_eg.cpp` lines 126–131). |
| `bots.EG_FARM_MINUTES` | 90 | Minutes camped before Jeuno. 0 is treated as 90 (`bot_eg.cpp` lines 136–138). |

The sit length is the existing `bots.BAZAAR_SIT_MINUTES` (default 120), through `sitLength()` in `bot_shop.cpp`. `bots.BAZAAR` does not have to be on. Prices still use `bots.BAZAAR_MARKUP` and the auction-house median. A short party still uses `bots.PARTY_RECRUIT_MINUTES`.

## What changed

`bot_eg.cpp` is new. The module glob picks it up when this directory is the bots module.

- Forming: `egMaintain` (`bot_eg.cpp` 1160) runs from the grouping tick (`bot_module.cpp` 769), before `formParties`. It claims six online level-75 bots who are not citizens, not in a party, and not already recruiting. Tank, then healer, then a THF if someone already is one, then support, then damage. The leader is the tank when there is one. Jobs change only through `partyJob` / `takeJob`, and only for a job whose stored level is already 75. Invites are the existing `beginRecruit` queue.
- `PartyRecruit.farm` (`bots.h` 456) makes `formParties` skip that row (`bot_module.cpp` 1241), skip those bots as candidates (1363 and 1460), and skip them in `askSeekers` (1548). `isFree` (`bot_module.cpp` 2510) is false while `egFarm` is set, so balance, rotate, and session logout leave a party that is still filling.
- Camps: `startHeadOut` (`bot_ai.cpp` 1664) calls `egPlace` for a farm party and does not use the leveling table. Zones rotate Halvung (62), Mount Zhayolm (61), Aydeewa Subterrane (68). Party 2 starts on Zhayolm and party 3 on Aydeewa. A zone another farm party is camping, or has reserved as its start, is skipped when another zone is open (`zoneTaken`).
- Targets, hardcoded and then checked with `dropList()` the way the Z1b index does: Antares, Zhayolm Apkallu, Volcanic Leech, Wamoura Prince at level 80 or below, Phasma, Fire Elemental, Earth Elemental, Cave Tiger. A mob whose spawn x and z are both 0 is skipped until it has a real point. A living spawned non-pet neighbor inside 10 yalms is refused (`kFarmLink`, `bot_eg.cpp` 47). `kLinkRadius` in `bot_pull.cpp` is unchanged. The filter is `egAllowsPull` (`bot_pull.cpp` 669 and 710), not `choice.only`.
- Treasure: one 0x041 lot or 0x042 pass per bot per tick (`bot_eg.cpp` around 1049). Exclusive and Rare are passed. So are currency, equipment, weapons, linkshells, echo drops, silent oil, and prism powder. The lot line is once per pool slot and item.
- A real player in the party or the alliance (`egAct`, `bot_eg.cpp` 1233): pass, no new pull, no new camp, no Jeuno. Existing combat and follow stay. A player fighting within 30 yalms of the camp yields it (1108). The current fight finishes first if the party is busy.
- Jeuno: after the camp clock, or when a member has fewer than 3 free inventory slots and something a bazaar can list. The clock starts once they are camped. `beginFarmSit` (`bot_shop.cpp` 1827) uses kind 4, the Lower Jeuno row (`kLowerRow`, 1087), and does not set `Activity::Bazaar` (a party member's activity is cleared in `think`). `egAct` (`bot_ai.cpp` 4969) returns true for the sit, so the recruit-zone travel does not pull them back. `bazaarProtects` (`bot_shop.cpp` 1749) keeps farm goods from the bag purge even when `BAZAAR` is off, and `listsItem` (1180, 1186, 1204) will list shells and claws instead of handing them to the auction house.
- Census, only while `EG_FARM` is on, first call arms a 10 minute timer: `bots: eg: parties {}, farming {}, selling {}` (`bot_eg.cpp` 1155).

Other logs:

- `bots: eg party <id> forms (<name job>, ...)` (946), once six of the roster are in the party.
- `bots: eg party <id> farms <mob> at <zone>` (1333).
- `bots: eg party <id> yields camp to <player>` (1108), once per yield.
- `bots: eg party <id> lots <item>` (1049).
- `bots: eg party <id> heads to Jeuno` (1077).

Two extra lines, not in the job list: `disbands: short for N minutes` (1202) and `has no open camp` (1340, once until a camp exists).

Turning `EG_FARM` off while a party is up disbands that party and clears the flags (`bot_eg.cpp` 1162). A boot with the switch off never sets `egFarm` or `farm`, and every hook returns without touching a bot, a party, or a pull.

## Assumptions

- The job wins where it disagrees with the design: setting names are `EG_*`, the run is 90 minutes, Exclusive and Rare are both passed, and a player fighting within 30 yalms yields the camp immediately. The design's note that Rare can be bazaared on this server is not followed.
- "Rare" on a drop rate (the high-quality scorpion shell line in the yaml) is not the Rare item flag. The shell is lotted and listed unless the live item has Exclusive or Rare.
- Seals are Exclusive, so they are passed.
- The Lower Jeuno row is the design point (-21, 0, -43), then about 3 yalms southwest, six spots. It was not checked on the navmesh. The auction counters are about 12 yalms from the first spot; the zone lines are farther than the 12-yalm line clearance.
- Weather and night mobs are not on a clock in this code. They count only once `Spawn()` has given them a non-zero point.
- Job change happens only when `JOB_CHANGE` is on and `canChangeJob` allows it (town, no party, idle). Otherwise the six are whoever is already level 75. A THF is included only if one is already THF. `BOT_PARTIES` is not required.
- A bag full of gear only does not send them to Jeuno. Someone must be under 3 free slots and holding a sellable stack.
- A sit that never finishes is abandoned after 180 minutes. The walk to the row gives up after 30 minutes, the same cap an ordinary bazaar approach uses.
- After a sit, the next camp is the next zone, so one party does not stay on Antares.
- A real player who joins during the Jeuno trip ends the sit. The clock is left already due, so they go to Jeuno once that player is gone.
- Region spawn points of (0, 0) are skipped. That matches `mob_entity.cpp` leaving `m_SpawnPoint` unset until `Spawn()`.

## Test plan for M1RV

This environment cannot compile or log in. On the test server:

1. `EG_FARM` false. Boot, watch a normal party form and camp. There should be no `bots: eg` lines, and bazaar, auction, and party behavior should match the build without this job.
2. `EG_FARM` true, `EG_PARTIES` 1, at least six level-75 bots online who are not citizens. Log `bots: eg party <id> forms (...)` with a tank, a healer, and damage. They should not invite a real player.
3. They head to Halvung and log `farms Antares at Halvung` (or the live zone name). They pull Antares, not the other Halvung mobs. An Antares with another monster inside 10 yalms is left alone. A Wamoura Prince above 80, later, is left alone.
4. On a drop, claws and shells are lotted (`lots`). An Exclusive seal, and any Rare item, is passed. A real player in the party or the alliance makes every bot pass, and the puller stops taking new mobs. The party still fights what it is already on.
5. A real player fighting within 30 yalms of the camp logs `yields camp to <name>` and the party moves. A player standing there, not fighting, does not move them.
6. After 90 minutes camped, or when a member has fewer than 3 free slots and a sellable stack, log `heads to Jeuno`. Each member opens a bazaar on the Lower Jeuno row. A player can buy a claw or a shell. With `BAZAAR` false, the sit still happens, and the purge does not delete the shells before they arrive.
7. After the sit they farm the next zone (Mount Zhayolm, then Aydeewa), not Antares again.
8. `EG_PARTIES` 2. The two parties do not both camp Halvung.
9. Set `EG_FARM` false while they are up. The farm party disbands, and the eg lines stop.
