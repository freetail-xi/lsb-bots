# Job PE notes

Pool bots (`key_bot` 0) walk nation missions, the job-unlock quests already in `ju::kSteps`, and Gobbiebag. `POOL_ERRANDS` defaults off. `FRESH_START` forces it on. Beastmaster is not started here (Job BS). Nothing is granted, and nothing is teleported.

This tree was not compiled. The game client was not launched.

## Switch off

`poolErrandsOn` (`bots.h:309-312`) is false when `FRESH_START` is off and `bots.POOL_ERRANDS` is missing or false.

A pool bot still fails the mission gate (`bot_mission.cpp:5119`), the job-unlock gate (`bot_mission.cpp:4708`), and the Gobbiebag gate (`bot_bags.cpp:795`). `unlockHasRunner` (`bot_goals.cpp:232-242`) is still only a cohort bot, so an unlock, nation missions, and a short bag still block as `not built yet`. `otherBotNear` (`bot_mission.cpp:1216-1219`) keeps the old "any other bot holds the spot" wait. No `(pool) starts mission` line and no `waits for` line.

## Switch on

`poolErrandBot` (`bots.h`) is a non-citizen whose row cohort is 0. A Keystone, Yamato, Famiglia, or Harem row keeps that cohort when its switch is off, so it is not treated as pool. `haremBot` is still set only while HAREM is on.

### Nation missions

`onMission` admits a pool bot (`bot_mission.cpp:5119`). `MISSIONS` is still required. While the card is steering (`GOALS` and `FRESH_START`), the appetite gate is unchanged: none skips the runner, some stops once mission 1-3 is complete, all follows the rank switches (`bot_goals.cpp:746-758`). With the card not steering, appetite is not applied and the runner's own switches decide, the same way a cohort bot already works.

Party members of the same nation walk together. `errandMate` (`bot_mission.cpp:1519-1529`) pairs pool with pool and a cohort with its own cohort. `collectPeers` (`bot_mission.cpp:1537`) and `partyAllows` (`bot_mission.cpp:3639`) use that. A pool bot is not pulled into a cohort mission party.

The first errand of the login waits `charId % 120` seconds (`kPoolStartSpread`, `bots.h:289`; `poolStagger`, `bots.h:1237-1262`). Job unlock, the mission check (`bot_mission.cpp:5209`), and Gobbiebag (`bot_bags.cpp:863`) share that one wait.

At most 6 pool bots walk the same mission fact (`kPoolStepCap`, `bots.h`). `countPoolMissionStep` (`bot_ai.cpp`) counts trips whose fact matches, skipping a follow, a job quest, and a rank trip. The fact index is stored when the trip is taken, including when combat returns before `runFact`. A seventh drops the trip and waits one mission check. A bot already on that fact keeps walking.

Starting a mission logs `bots: <name> (pool) starts mission <nation> <id>` once per nation and mission id. The pair is remembered on the bot, so a new trip for the same one does not log again. San d'Oria 1-1 is `sandoria 0`.

### One party at the NPC

`npcQueuePlace` (`bot_mission.cpp`) counts other parties inside 6 yalms whose lowest character id is lower than ours, and only when that bot is Normal, not a citizen, and on a mission or bag trip aimed at this NPC. Idle bots, citizens, and anyone zoning do not take a place. Place 0 may talk. Anyone else waits. A pool wait that lasts a minute gives up the way a real player does: the mission trip backs off, and the bag trip releases and waits again. With the switch on, `otherBotNear` uses that order, so two parties do not both stand and refuse to talk. With the switch off it is the old check.

A pool bot who is waiting logs `bots: <name> waits for <npc> (queue <n>)`. `<n>` is how many parties are ahead. The same line is used at Bluffnix. The queue is not applied once the talk has been sent or the cutscene is open. A cohort bot does not log it. A real player within 6 yalms still holds the spot and then backs off; that path is unchanged.

### Job unlocks

The card sets `jobWant` when the current goal is an unlock that has rows (`bot_goals.cpp:740`). `takeJob` does the same for a locked job 7 through 15 other than beastmaster (`bot_gear.cpp:1995`). `jobUnlock` walks that job for a pool bot (`bot_mission.cpp:4708`) and does not scan the extra plan the way a cohort bot does. Beastmaster (`kBstJob`, `bots.h:295`) is cleared and left blocked as `not built yet`. The seven expansion jobs still have no rows.

### Gobbiebag

`onBags` runs for a pool bot when `PLAYER_BAGS` is on. `FRESH_START` forces that on. The walk is the existing one: the inventory size matches a Gobbiebag step, and Jeuno fame is high enough. A short fame logs the existing `bag quest waits: Jeuno fame` line and does not talk. The `not built yet: gobbiebag` diary line is not written for a pool errand bot. A pool bot in a party with another pool bot waits, the same way a cohort party does, instead of leaving for the bag or for an unlock item.

## Log lines

- `bots: <name> (pool) starts mission <nation> <id>`
- `bots: <name> waits for <npc> (queue <n>)`

Cohort lines (`mission accepted`, `job quest`, `bag quest accepted`, `unlocked`) are unchanged.

## How to test alone

1. Leave `POOL_ERRANDS` off and leave `FRESH_START` off. Restart. A pool bot does not log `(pool) starts mission`. A cohort bot's mission line is unchanged. `FRESH_START` cannot be on at the same time: it forces `POOL_ERRANDS` on. Subjob, limit breaks, Maat, beastmaster, and the seven expansion jobs still block as `not built yet` when the card is steering.
2. `POOL_ERRANDS` on (or `FRESH_START`, which forces it), `MISSIONS` on, `BOT_PARTIES` off. One pool bot, `key_bot` 0, not a citizen, San d'Oria, level 12, appetite not none. Within about two minutes of login the map logs `bots: <name> (pool) starts mission sandoria 0`. It does not log that for a second pool bot once six are already on that fact. A new trip for the same nation and id does not log it again.
3. Two pool bots of the same nation online together. The later one at the gate guard logs `bots: <name> waits for <npc> (queue 1)` and does not talk over the first.
4. Gobbiebag, separate from the mission watch: `PLAYER_BAGS` on, inventory size 30, Jeuno fame rank 1, `MISSIONS` off so the mission trip is not holding the tick. The bot logs `bag quest accepted The Gobbiebag Part I`, then `bag quest complete The Gobbiebag Part I (inventory 35)` after the four turn-ins (dhalmel leather, steel ingot, linen cloth, peridot) are bought, crafted, gathered, or hunted. Fame under 1 logs `bag quest waits: Jeuno fame` and the size stays 30.
5. A pool card whose unlock is paladin, dark knight, bard, ranger, samurai, ninja, dragoon, or summoner logs `job quest` and then `unlocked`. A beastmaster card still logs `goal blocked: unlock BST (not built yet: unlock BST)` and does not walk Brutus.

## Not confirmed

- The manager compiles this tree. It was not compiled here, and the client was not launched.
- A full party of six pool bots rotating one talker was not walked. The peer list is the cohort one, with the pool pairing above.
- Whether each Gobbiebag turn-in is on a vendor this bot can use was not rechecked. A miss logs the existing wait line.

## Review fixes

- bot_bags.cpp party hold: fixed. `holdsCohortParty` holds a pool errand bot who is in a party with another pool errand bot, so the Gobbiebag walk and a job-unlock item fetch wait instead of calling `leaveParty`.
- bot_mission.cpp npc queue: fixed. `npcQueuePlace` counts only a Normal, non-citizen bot whose mission or bag trip is aimed at this NPC. `waitNpcQueue` and the Bluffnix wait give up after 60 seconds, then backoff or release.
- bot_bags.cpp queue during a talk: fixed. The pool queue runs only while the trip has not acted and the character is not in an event. `talkAt` uses the same guard.
- bots.h pool bot: fixed. The row's cohort is stored on the bot, and `poolBot` is cohort 0, so a Harem row is not a pool bot when HAREM is off.
- bot_mission.cpp step cap: fixed. A pool trip still on fact 0xFFFF is given the fact index before the combat return, so the cap counts it.
- bot_mission.cpp start log: fixed. The last nation and mission id are kept on the bot, and the line is `bots: <name> (pool) starts mission <nation> <id>`.
- bot_mission.cpp login delay: fixed. When the wanted job is already unlocked, that tick keeps the stagger's `jobNext` instead of clearing it.
