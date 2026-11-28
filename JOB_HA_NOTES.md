# Job HA notes

Vanadiel's Harem is cohort 4. Work is only in this worktree. `settings/bots.lua` was not touched. The game was not launched. The manager compiles.

`key_bot` 4 is the Harem. 0 is the pool, 1 Keystone, 2 Yamato, 3 Famiglia. `flagKeyBots` still updates only `key_bot = 0`, so a 4 is not rewritten into a 1 (`bot_pool.cpp`, the comment above the Keystone update). `flagHarem` runs first (`bot_module.cpp:553`), then `flagKeyBots`.

## Switches

Read with `settingOr`. Added to `settings/bots.lua.example` only.

| key | default | where |
| --- | --- | --- |
| `HAREM` | false | `settings/bots.lua.example:159`, `haremOn` `bots.h:201` |
| `HAREM_ONLINE` | 18 | `example:160` |
| `HAREM_SIZE` | 25 | `example:161` |
| `HAREM_LINKSHELL` | `VanadielsHarem` | `example:162` |
| `HAREM_HOME` | `jeuno` | `example:163` |
| `HAREM_NM` | false | `example:164`, `haremNmOn` `bots.h:229` (also requires `HAREM`) |
| `CITIZEN_JEUNO` | 0 | `example:126`, `citizenJeuno` `bots.h:237` |

There is no `HAREM_VOICE`, `HAREM_HNM`, `HAREM_HNM_LOT`, or `HAREM_FORCE_POP`. Voice and Jeuno gossip ride `HAREM`. The owner's invite rule replaces the design's strict HNM rules: no empty-zone lockout, no weekly cap, no force-pop. Pop items are never traded. Loot priority for a real player in the pool is the existing `LOOT_PASS` path.

`endgameBot` (`bots.h:1090`) is still Keystone, Yamato, and Famiglia. The Harem does not take Sky, Sea, Dynamis, missions, bags, or the hourglass. `free75` (`bot_eg.cpp:627`) also returns false for a Harem bot, so the hourglass farm does not claim one.

## Key off

`HAREM` false: `flagHarem` returns immediately, so no new row is flagged. `cohortOn(4)` is false, so nobody is logged in as Harem. A row already stored as `key_bot = 4` is counted with the plain pool and logged in as cohort 0 (`bot_module.cpp:808`, `bot_module.cpp:1436`, `bot_module.cpp:2336`). The flag is not cleared. The shell is not created, the voice is not appended, Jeuno citizens do not get the Harem line (`cityGroupLine` skips a row whose switch is off), and `haremTick` / `haremSteer` / `haremHear` do nothing.

`HAREM` on and `HAREM_NM` false: the roster, Jeuno home, pearl, voice, and linkshell chatter run. Parties use ordinary camps. `haremHunt` is false, so `startHeadOut`, the puller, and `autoCamp` are unchanged (`bot_ai.cpp:8541`).

`CITIZEN_JEUNO` 0: every citizen stays in `CITIZEN_ZONE`.

## Cohort table

`cohortRows()` is four rows (`bots.h:1522-1528`).

| id | word | switch | online | linkshell | home | stays up | voice |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 4 | harem | `HAREM` | `HAREM_ONLINE` (18) | `HAREM_LINKSHELL` (`VanadielsHarem`) | `HAREM_HOME` (`jeuno`) | no, sessions rotate | `kHaremVoice` `bots.h:1486` |

Side counts are five slots, index 0 the pool and 1-4 the cohorts: `flagged` `bot_module.cpp:561`, `rows` `bot_module.cpp:804`, `countSides` `bot_module.cpp:1233`, `sideTarget_` / `sideRows_` / `nextCensus_` `bot_module.cpp:3158-3160`. The drain sum includes slot 4 (`bot_module.cpp:826`). Login order is Yamato, Keystone, Famiglia, Harem (`bot_module.cpp:1373`). `login` sets `haremBot` (`bot_module.cpp:2331`). The session roster is 4 (`bot_module.cpp:2370`, `bot_module.cpp:3058`). `cohortStaysUp` is false for this row, so they rotate like Keystone and do not count toward `MAX_ONLINE`.

`poolCohort` / `botCohort` return 4 only while `HAREM` is on (`bots.h:1238`, `bots.h:1259`). `loginNext` already skips `cohort >= 2` for the pool, so a flagged 4 never fills a pool slot.

Home city `jeuno` (`bots.h:1275`): meeting zone Lower Jeuno 245, also Ru'Lude 243, Upper Jeuno 244, Port Jeuno 246. Parties form in Lower Jeuno. No free NM: `pointHome` (`bot_harem.cpp:474`) points the recruit at `cohortLoginPlace(4)`, and the leader zones there only when she is not already in that place's zone (`bot_harem.cpp:1123`). `HAREM_HOME` of `bastok` therefore stays in Bastok once she arrives. They do not fall back to `kCamps`.

Linkshell color `0xD14A` (`bots.h:1444`). Slot 2 when Wanderers is already in slot 1, otherwise slot 1 (`bot_linkshell.cpp:449`). `offersHarem` `bot_linkshell.cpp:244`. A player who asks a Harem bot for a pearl gets `VanadielsHarem`, after Yamato and Famiglia and before Keystone (`bot_linkshell.cpp:382`).

Voice is two sentences on `describe` through `cohortVoice` case 4 (`bots.h:1498`). Linkshell chatter is spawn rumours and claims (`bot_chat.cpp:2628`), on the same `CHAT_LINKSHELL_MINUTES` timer as the other shells, and only while `HAREM` is on.

## Who is flagged

`flagHarem` `bot_pool.cpp:946`. A row must be `key_bot = 0`, not one of the `CITIZENS`, race Hume F / Elvaan F / Tarutaru F / Mithra (2, 4, 6, 7), live main level at least 20, and have reached Jeuno: `chars.pos_zone`, `chars.home_zone`, or `bot_pool.zone` in 243-246. Highest level first, then name. Cap `HAREM_SIZE`.

A card whose job is 0 or above 22 is rewritten to the scarcest party role still under the Keystone quota (PLD 7, WHM 3, RDM 5, otherwise THF 6), both `job` and `card_job`, then `key_bot` is set to 4 (`bot_pool.cpp:1055-1057`). A job that already fits (1-22) is not rewritten. The flag is never cleared.

A woman who logged out in the field, with neither home nor last zone in Jeuno, is not flagged. That is the owner's "reached Jeuno" rule.

## Citizens

`CITIZEN_JEUNO` is how many of the existing citizen ids live in Lower Jeuno 245. They are the highest of those ids; the rest stay in `CITIZEN_ZONE` (`bindCitizenHomes` `bot_citizen.cpp:385`, `citizenHomeZone` `bot_citizen.cpp:401`). `placeCitizen` (`bot_citizen.cpp:412`) and `citizenAct` (`bot_citizen.cpp:554`) use that home. `loginNext` binds homes and only logs a citizen whose home zone is on this map (`bot_module.cpp:1391`).

`cityGroupLine` (`bot_world.cpp:556`) already adds one line when the speaker is in a cohort's home city and that switch is on. A citizen standing in Jeuno gets the Harem line while `HAREM` is on. `cohortDeeds` is five slots so a Harem party's return is remembered (`bot_world.cpp:467`).

## The NM table

Source: `NM_DESIGN.md` section 2, the table that starts `| Lv | Zone |`. `tools/build_harem_nms.py` reads that table and zone ids from `/home/cocien/src/server-grokbuild/scripts/enum/zone.codegen.lua`, and writes `bot_harem_data.h`. Do not edit the header by hand. 235 rows. `kind` 0 is a field lottery. `Out` or `Repop` of 1260 minutes or more is `kind` 1 (long, scheduled as an HNM). That is Aiatar, Fradubio, and Imdugud. Fraelissa stays `kind` 0; her placeholder is Fradubio.

Appended after the table, from the server scripts (read only):

- Serket, zone 200, level 70, `kind` 1. `scripts/zones/Garlaige_Citadel/mobs/Serket.lua` respawns `math.random(75600, 86400)`.
- Tiamat, Jormungand, Vrtra, Cerberus, Hydra, Khimaira as `kind` 1 at the levels in the header.
- Era kings `kind` 2, `which` 0 NQ and 1 HQ, server var `[HNM]Fafnir`, `[HNM]Adamantoise`, `[HNM]Behemoth`. Spawn code: `scripts/modules/era/lua/era_hnm_system.lua` (pop 21h plus 0-6 half hours, streak).

`haremTick` (`bot_harem.cpp:865`, called from `bot_module.cpp:977` before `think`) does not read `xi.module.registry`. The loader empties that table after each module file. Era is on when Fafnir, Adamantoise, or Behemoth `onMobDespawn` is the `era_hnm_system` override, or when `[HNM]Fafnir` is already nonzero (`bot_harem.cpp:875`). The probe runs at once, then at most once a minute. The tree's `era_HNM_System` is `setEnabled(false)`, and the live kings are `???` item trades. While that module is off, or the three king zones are still missing after five tries, kings are skipped and this is logged once: `bots: harem skips kings (item-pop only; era_HNM_System is off)` (`bot_harem.cpp:934`).

If the era module is on, a live unclaimed king is due whatever the streak says (`kingDue` `bot_harem.cpp:319`). The streak (`var + "_C"`) only predicts a pop that has not happened: HQ (`which` 1) when the streak is greater than 6, NQ while it is 6 or less. A prediction is skipped when the other form of that same server var is already up, so an early Nidhogg is not ignored in favour of Fafnir. The era script can also roll HQ once the streak is above 3; that roll is not stored, so this side does not guess it, and instead hunts whichever form is actually standing. Otherwise a king is due when `[HNM]…` pop time is within 30 minutes or already past. `pop == 0` means not scheduled.

Long NMs (`kind` 1) are due when the named mob is up, or `SpawnHandler::getRemainingRespawnTime` is 30 minutes or less (`bot_harem.cpp:353`). Field rows are camped when the zone is loaded and a spawn point or a live placeholder is known. A zone that is not loaded on this map is skipped.

## The hunt

`HAREM_NM` only. `haremSteer` `bot_harem.cpp:1060`.

Which NM: the party's average through five above it has to overlap that NM's own `lo`–`hi` (`fitsLevel` `bot_harem.cpp:518`). A party already at the 75 cap may also take an HNM or king whose low level sits above that reach, which is how Fafnir, Nidhogg, Aspidochelone, and King Behemoth are reached. A party averaging 70–75 may also take a kind 1 or 2 NM whose low level is at least 70 and no higher than the party, which is how Adamantoise, Behemoth, and Serket are reached. Outside the Vana hour window (`Hours` in the table; 255 means all day) the row is skipped. One party per name (`held`, keyed by the leader id). A long or king row that is due is preferred over a field row. Any death of the named mob, seen in a loaded zone, increments the window generation (`noteDeaths` `bot_harem.cpp:676`). A king pair shares one generation, keyed by the server var. A bot kill also rests that name for `Out` minutes. A foreign claim drops the hunt and does not start the out-timer. A hunt that reaches the spot and never sees the mob releases after the 30-minute window plus 15 minutes, and that name rests 15 minutes so it is not taken again on the next tick (`bot_harem.cpp:1112`, `bot_harem.cpp:1235`).

"About to spawn" is 30 minutes (`kSoon` `bot_harem.cpp:38`).

Before leaving, the leader tells each eligible real player: online, not in a party, not a pool character, main-job level passing `fitsLevel` (the same band as the hunt, so a level-75 player is asked about kings above the cap and about Adamantoise, Behemoth, and Serket). One tell per player per NM window. The key is `charId|serverVar|windowGen` when the row has a server var, so Fafnir and Nidhogg share one window, and `charId|name|windowGen` otherwise (`windowKey` `bot_harem.cpp:410`). The line is `{nm} is up|due in {zone}, {when}. Want in on the claim?` (`bot_harem.cpp:436`). The log is `bots: harem {leader} asks {player} in on {nm} ({zone})` (`bot_harem.cpp:461`). No one eligible: they leave immediately. Otherwise they wait 2 minutes (`kAskWait` `bot_harem.cpp:37`).

A tell is heard in `handleChat` (`bot_chat.cpp:1715`) via `haremHear` (`bot_harem.cpp:941`) only when the recipient is the leader who asked. A yes (`yes`, `yeah`, `yep`, `yup`, `sure`, `ok`, `okay`, `i'm in`, `im in`, `count me in`, `i'll come`, `ill come`) queues the invite on the existing `bot.invites` path. A word of those is ignored when the previous word negates it (`not sure`). A no (`no`, `nah`, `nope`, `pass`, `not today`, `i'm out`, `im out`) declines; `no problem` is not a no, and `pass by` is not a pass. If both match, no wins. Anything else is a normal tell, and also goes to `askHuntReply` (`bot_brain.cpp:1466`) when `LLM_ORDERS` is on. The tools are `hunt_yes`, `hunt_no`, and `no_action`. `brainOutcomes` (`bot_brain.cpp:1527`) calls `haremJudge` and does not turn the line into a party order. The log is `bots: party brain on "{text}": hunt_yes|hunt_no|no_action`. A failed request or `no_action` stays pending until the 2 minutes run out. Silence or a no: the bots hunt. A player who said not to be invited is not asked (`bot_harem.cpp:446`).

The invite skips `fitsBand` only for a yes on that leader's own hunt (`haremAccepted(leader, name)` `bot_harem.cpp:985`, `bot_ai.cpp:8318`). A yes to another Harem leader does not. A full party kicks one bot, remembers the name (`haremHoldRoom` `bot_harem.cpp:1026`), and sends the invite once the party shows five members. If nobody can be kicked, or ten seconds pass with the party still full, the name is dropped (`bot_ai.cpp:8244`). A `/prcmd` join from someone who was asked counts as a yes even outside the party band (`haremExpects`, `bot_ai.cpp:8146`), unless they have refused invites. The join marks that leader's Ask answered and queued (`haremMarkYes` `bot_harem.cpp:1009`, `bot_ai.cpp:8192`), so she does not wait out the rest of the two minutes. The client packet is the existing solicit. Log when it is sent: `bots: harem invite {player} by {leader}`.

Field: one party of 6. Long and kings: if `ALLIANCE` is on, the hunt leader sends up to two alliance invites to other Harem party leaders who have at least 5 members and whose average passes `fitsLevel` for that NM (`bot_harem.cpp:1181`, `sendAllianceInvite`). A low-level party is not called into an HNM or king. `keyAllianceAccepts` accepts that for cohort 4 even when `KEY_ALLIANCE` is off (`bot_keyalliance.cpp:621`). `keyAllianceGather` is true only for the other parties, so they follow and skip camp; the hunt leader does not (`bot_keyalliance.cpp:593`). `keyAllianceTick` does not walk cohort 4 (`bot_keyalliance.cpp:527`, `bot_keyalliance.cpp:575`). `gClock` stays 4 slots. The Harem does not do the entry-item raids.

Movement does not use the puller. Notorious mobs are not `MobType::Normal`, and a region spawn can sit at 0,0 until it pops. The leader sets `focusTarget` the way `walkNm` does, and `combatTarget` already fights that id. A real player's claim (`m_OwnerID` set, owner not in the party or alliance, and not a pool character) drops the hunt. `startHeadOut`, `autoCamp`, and `pull` are skipped for a Harem party while `HAREM_NM` is on (`bot_ai.cpp:8567`, `bot_ai.cpp:8763`, `bot_ai.cpp:9000`). An empty zone does not freeze them (`bot_ai.cpp:8638`). `haremSteer` takes the tick only when it zones or walks (`bot_harem.cpp:1126`, `bot_harem.cpp:1197`, `bot_harem.cpp:1210`). Standing at the spot, waiting on asks, and idling at home return false, so `think` still rests, casts, and follows an order (`bot_ai.cpp:8544`). While a mob is already attacking the party, it also returns false. Zone-loop drops skip `haremBot` (`bot_ai.cpp:6495`, `bot_ai.cpp:7319`). Members follow the recruit spot the leader writes when the wait ends.

## Build

`bot_harem.cpp` is a new file next to the other `bot_*.cpp` sources. This worktree has no source list. A manager build that globs `modules/bots/*.cpp` will compile it. The server tree was not edited.

## Earlier review fixes

1. Kings were never due, because `haremTick` looked for `era_HNM_System` in `xi.module.registry` after the loader had emptied it. Era is on when Fafnir, Adamantoise, or Behemoth `onMobDespawn` is the `era_hnm_system` function, or when `[HNM]Fafnir` is nonzero (`bot_harem.cpp:797`). The same skip log still fires when neither is true (`bot_harem.cpp:849`).
2. A yes into a full party kicked a different bot every tick, and a missing `spareBot` put the name back forever. The leader now kicks once, marks the name pending (`haremHoldRoom` `bot_harem.cpp:927`), waits until the party shows five members, and drops the name if nobody can be kicked or 10 seconds pass (`bot_ai.cpp:8240`).
3. After a field NM died, a live placeholder was taken as the new focus before the kill check, so the hunt never released. The named mob is checked first: `sawNm` and the NM no longer alive releases with the out-timer (`bot_harem.cpp:1111`) before any placeholder is focused.
4. `pickIndex` kept an NM only when `nm.lo` was the party average +1 through +5, so a level-75 party never reached 85/90 kings and a level-70 party missed 70 NMs. The party's average through five above it now has to overlap that NM's `lo`–`hi`. A party at the 75 cap may also take an HNM or king whose low level is above that reach (`fitsLevel` `bot_harem.cpp:455`).
5. A held NM stayed locked after logout, disband, a new leader, or the hunt party becoming a follower in another Harem alliance. `releaseStale` drops a hunt whose leader is no longer leading her own party, or whose party is not the alliance main (`bot_harem.cpp:665`, called from `bot_harem.cpp:853`). `haremSteer` releases in those same cases when it still runs (`bot_harem.cpp:968`, `bot_harem.cpp:979`).
6. Travel and the ask wait returned true from `haremSteer`, so `think` never reached engage. When `PTarget` is already attacking someone in the party, the same test as the idle stand, `haremSteer` returns false and does not zone or walk (`bot_ai.cpp:8543`, `bot_harem.cpp:984`).
7. `haremHear` consumed every tell from a player with an open ask, to any bot, and treated `not sure` as yes, `no problem, I'm in` as no, and `I'll pass by` as no. Only a tell to the asking leader is handled (`bot_harem.cpp:863`, `bot_chat.cpp:1715`). Negations are checked before yes words, `no problem` is not a decline, and `pass by` is not a pass (`replyKind` `bot_harem.cpp:643`). Unclear text returns false so pearl, invite, and chat still run; the party brain is still asked when `LLM_ORDERS` is on.
8. Players who had refused invites were still told and a join from them counted as yes. `askPlayers` skips `invitesRefused` (`bot_harem.cpp:446`), and `haremExpects` does too (`bot_harem.cpp:996`).
9. A hunt that reached the spot with nothing alive and the NM never seen stood forever. Each hunt gets a deadline of the 30-minute window plus 15 minutes (`bot_harem.cpp:1012`) and `release(false)` after it (`bot_harem.cpp:1126`). The name then rests 15 minutes, so a king marked due while the other form is up is not locked again on the next tick.
10. With `HAREM` false, rows already flagged `key_bot = 4` were counted in the Harem side and never logged in, against the example's "false leaves them in the pool". Those rows are counted as plain (`bot_module.cpp:808`), filled from the pool (`bot_module.cpp:1436`, `bot_module.cpp:2280`), and logged in with `haremBot` clear (`bot_module.cpp:2336`). The stored flag is not cleared.
11. `citizenWaiting` only looked at `CITIZEN_ZONE`, so a Jeuno citizen did not hold the pool login. It now waits on any available citizen whose `citizenHomeZone` is on this map (`bot_module.cpp:2227`).
12. `windowGen` incremented only when the bots released a hunt as a kill, so a real player's kill never opened another ask. Any death of that named mob in a loaded zone increments it (`noteDeaths` `bot_harem.cpp:734`). A bot kill still starts the `Out` rest (`bot_harem.cpp:502`).

## Review fixes

1. Fixed. An early HQ king was ignored because the streak gate ran before the live-mob check, and the NQ row stayed due on the shared pop time. `kingDue` (`bot_harem.cpp:319`) hunts a live unclaimed king first. The streak only predicts a pop that is not up, and that prediction is skipped when the other form of the same server var is already up (`otherFormUp` `bot_harem.cpp:298`).
2. Fixed. Asks used a strict `lo`–`hi` check, so a level-75 player was never told about HNMs or kings. `askPlayers` now uses `fitsLevel` (`bot_harem.cpp:450`).
3. Fixed. Parties averaging 71–75 missed Adamantoise, Behemoth, and Serket (all 70) because `hi >= avg` failed and the cap clause only matched NMs above `avg + 5`. `fitsLevel` (`bot_harem.cpp:518`) also matches a kind 1 or 2 NM when the average is at least 70, at least the NM's low level, and that low level is at least 70.
4. Fixed. With no NM, the leader compared her zone to hardcoded Lower Jeuno 245 and then travelled to `cohortLoginPlace(4)`, so another home re-zoned every tick. She travels only when her zone is not `place->zone` (`bot_harem.cpp:1123`).
5. Fixed. `haremSteer` returned true whenever she was not in combat, so `think` never reached rest, casts, or follow. It returns true only on a tick that zones or walks, and false while she stands, waits on an ask, or idles at home (`bot_harem.cpp:1129`, `bot_harem.cpp:1148`, `bot_harem.cpp:1239`).
6. Fixed. `haremAccepted` matched a yes on any leader's hunt, so a second full party with that name queued kicked a bot every tick. It now takes the leader's char id and matches only her hunt (`bot_harem.cpp:985`). The three call sites pass `bot.charId` (`bot_ai.cpp:8200`, `bot_ai.cpp:8244`, `bot_ai.cpp:8318`).
7. Fixed. A kind 1 or 2 hunt alliance-invited any Harem party of 5 or more. The invite now also requires `fitsLevel(averageOf(other), nm)` (`bot_harem.cpp:1181`).
8. Fixed. A join request during the ask invited the player but left the Ask waiting, so the leader sat for the full two minutes. `haremMarkYes` (`bot_harem.cpp:1009`) sets that leader's Ask to yes and queued when the invite is sent (`bot_ai.cpp:8192`).
9. Fixed. The era probe compiled a Lua script every tick while the three king zones were not on this process, and never logged the skip. It retries at most once a minute and, after five misses, logs `bots: harem skips kings (item-pop only; era_HNM_System is off)` and stops (`bot_harem.cpp:875`, `bot_harem.cpp:925`).
10. Fixed. Tells were keyed by row index, so Fafnir and Nidhogg in one pop window each got a tell. The told set and `windowGen` now use the shared `serverVar` when the row has one, otherwise the NM name (`windowName` `bot_harem.cpp:401`, `noteDeaths` `bot_harem.cpp:734`).
