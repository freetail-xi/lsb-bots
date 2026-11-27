# Job WG notes

City groups. Keystone, Yamato, and Famiglia are rows in one cohort table. Work is only in this worktree. `settings/bots.lua` was not touched. Nothing was compiled here; the manager compiles. `python3 freetail/gen-windy-bots-18.py` was run (text only, no database). Copy `freetail/gen-windy-bots-18.py`, `freetail/new-windy-bots-18.sql`, and `freetail/check-windy-names.sql` into the server repo's `modules/bots/`. They do not belong in this fork's runtime.

`key_bot` is the cohort. `0` is the pool, `1` is Keystone, `2` is Yamato, `3` is Famiglia. The column is already `tinyint`, so `3` fits, and the SQL is safe to re-run.

## The cohort table

`bots.h:1445-1451` `cohortRows()`. Each row is a name, a `key_bot` value, a switch, an online cap, a linkshell name, a home city, a linkshell color, a voice string, whether the roster stays up, and whether chat is Japanese.

| id | word | switch | online | linkshell | home | stays up | voice |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | keystone | `KEY_BOTS` | `KEY_BOTS_ONLINE` (25) | `KEY_LINKSHELL` (`Keystone`) | `KEY_HOME` (`bastok`) | no, sessions still rotate | none |
| 2 | yamato | `JP_BOTS` | `JP_BOTS_ONLINE` (18) | `JP_LINKSHELL` (`Yamato`) | `JP_HOME` (`sandoria`) | yes | the Japanese-only instruction |
| 3 | famiglia | `WINDY_BOTS` | `WINDY_BOTS_ONLINE` (18) | `WINDY_LINKSHELL` (`Famiglia`) | `WINDY_HOME` (`windurst`) | yes | the Tarutaru family voice |

A switch that is off makes that group look like the pool (`botCohort`, `bots.h:1195-1209`; `poolCohort`, `bots.h:1176-1192`). Yamato's Japanese gate, `jp only`, the join handoff, and `JP_LLM_MODEL` still run only for cohort 2.

Home cities (`bots.h:1221-1228`):

| name | meeting zone | other areas |
| --- | --- | --- |
| bastok | Bastok Markets 235 | Mines 234, Port Bastok 236, Metalworks 237 |
| sandoria | Southern San d'Oria 230 | Northern 231, Port San d'Oria 232, Chateau d'Oraguille 233 |
| windurst | Windurst Woods 241 | Waters 238, Walls 239, Port Windurst 240, Heavens Tower 242 |

An empty or unknown home string uses that cohort's default (`cohortHomeName`, `bots.h:1248-1274`).

## Settings

`settings/bots.lua.example:147-157`, read with `settingOr` (`bots.h:137-196`). A missing key uses the default.

- `KEY_HOME = 'bastok'`
- `JP_HOME = 'sandoria'`
- `WINDY_BOTS = false`
- `WINDY_BOTS_ONLINE = 18`
- `WINDY_LINKSHELL = 'Famiglia'` (letters only; `''` creates no shell)
- `WINDY_HOME = 'windurst'`

`keyAllianceOn` (`bots.h:223-225`) is still `ALLIANCE` and `KEY_ALLIANCE`, and now any one of the three switches. With Famiglia off it is the old Keystone-or-Yamato check.

## Scheduler

Still one tick (`bot_module.cpp:788-815`). Cohort 2 and 3 are never part of the pool count, switch on or off, so they do not take a `MAX_ONLINE` slot. Cohort 1 counts as the pool only while `KEY_BOTS` is off, as before. `sideTarget_[0]` is the pool cap. `sideTarget_[1..3]` are the cohort caps, and only while that switch is on and a real player is around (or `KEEP_ONLINE`).

`loginNext` (`bot_module.cpp:1357-1374`) tries Yamato, then Keystone, then Famiglia, then the pool. One login per `LOGIN_INTERVAL`. `loginGroup` (`bot_module.cpp:1260`) is the old role mix (tank, healer, support, then damage), now keyed by cohort id. A Keystone login that cannot run still does not take a pool slot when the pool side is already full.

`login()` copies `windyBot` from `pool_` (`bot_module.cpp:2316-2318`). Yamato and Famiglia get no session length (`bot_module.cpp:2355-2357`, `cohortStaysUp` `bots.h:1398-1401`) and `rotate` skips them (`bot_module.cpp:3044-3045`). Keystone still gets a session and still rotates. An empty server still drains every cohort with everyone else.

Over-cap is per side (`classifyLogout`, `bot_module.cpp:2724-2755`). The drop order is pool (a non-citizen first), then Keystone, then Yamato, then Famiglia (`bot_module.cpp:860-887`). Census every 10 minutes, and the startup line, stay `bots: key bots: N/M online, keystone W wearing` and `bots: jp bots: N/M online, yamato W wearing` (`bot_module.cpp:614-618`, `889-920`). Famiglia uses `bots: famiglia bots: N/M online, famiglia W wearing`.

`flagKeyBots` still only flags cohort 0, and the SQL is `UPDATE ... SET key_bot = 1 WHERE name = ? AND key_bot = 0` (`bot_pool.cpp:838-840`). A `2` or a `3` cannot become a `1`.

## Home city

While a cohort's switch is on, `placeAndLogin` puts that member in a home-city zone this process runs (`bot_module.cpp:1152-1162`, `cohortLoginPlace` `bot_world.cpp:499-522`). The meeting zone is preferred. If this process does not run any of that city's zones, the claim is released and the city's map logs them in. That is the split-mode hook. With the switch off, Keystone still uses the old camp-or-home placement.

An idle member (no party, not on a mission, hourglass, or bag errand, not engaged, not zoning) who is not in the meeting zone uses `travel()` (`bot_ai.cpp:8953-8970`). That is the same zone change balance and camps use. A new party is seeded only in the meeting zone (`bot_module.cpp:1878-1881`). A party that has already left the city is left alone.

## Famiglia

Same party, mission, and endgame rules as Keystone, on cohort 3. `endgameBot` (`bots.h:1047-1050`) includes them while `WINDY_BOTS` is on, so the hourglass farm does not take them, missions use `sameCohort` (`bot_mission.cpp:1329-1332`), and a Keystone-only alliance decline does not log them as `isn't a key bot`. They party and quest with each other and with real players. They do not party with Keystone, Yamato, or the pool (`sameSide` `bot_module.cpp:1571`, the party-invite decline `bot_ai.cpp:7965`, the join-request decline `bot_ai.cpp:8149`). `askSeekers` still skips only Yamato, so Famiglia may invite a real player the way Keystone does.

`keyAllianceTick` walks every cohort whose switch is on (`bot_keyalliance.cpp:564-570`). Invites stay inside the cohort. The clocks are `gClock[4]` and `gRuns[4]` (`bot_keyalliance.cpp:63-64`). The log word is `famiglia`.

Linkshell color `0x6008` (`bots.h:1375-1376`), beside Wanderers `0xF5A3`, Keystone `0x3A7E`, and Yamato `0xC218`. `ensureLinkshell` opens a shell only while that cohort is on (`bot_linkshell.cpp:185`). Famiglia uses the Keystone slot rule: slot 2 when Wanderers is already in slot 1, otherwise slot 1 (`bot_linkshell.cpp:402-407`). An English pearl ask is handed out by whoever is wearing it (`bot_chat.cpp:2291`). Linkshell chatter is its own timer (`bot_chat.cpp:2595`).

## Voice

`cohortVoice` (`bots.h:1415-1424`) is appended to the chat request in `describe` (`bot_chat.cpp:1216-1219`). Keystone's voice is empty, so that prompt is unchanged. Yamato's voice is the same Japanese-only paragraph `describe` used to append. Famiglia's voice (`kWindyVoice`, `bots.h:1411-1413`) tells the model they are Tarutaru who grew up on mob-family dramas: the family, loyalty, respect, sit-downs, favours, nicknames for rivals, touchy about disrespect, three feet tall, and polite to Windurst's guards. No show names, catchphrases, or quotes.

## Citizens

A citizen's chat request gets one extra line when their zone is in a cohort's home city and that switch is on (`bot_chat.cpp:1206-1213`, `cityGroupLine` `bot_world.cpp:556-573`). The line names the group and the linkshell. If a party of that cohort has zoned back into the city from outside it, the line adds `Their party just came back from <zone>.` (`noteCohortReturn`, `bot_world.cpp:540-553`, called from `bot_module.cpp:2503-2506`). No other instruction is added. With every cohort switch off, the line is absent.

## The 18 rows

`freetail/gen-windy-bots-18.py` uses seed 18 and paths next to the script. It reads names from `new-bots-500.sql`, `new-key-bots-25.sql`, `new-jp-bots-18.sql`, and `taken-names.txt` when those files are in the same folder, then writes:

- `freetail/new-windy-bots-18.sql` — `CREATE` plus the `subjob` and `key_bot` `ALTER`s, then 18 inserts with `key_bot = 3`, level 75, nation Windurst, zone 241, `ON DUPLICATE KEY UPDATE name = name`. An existing row is left alone, including `charid`, `accid`, and `personality`.
- `freetail/check-windy-names.sql` — read-only `SELECT` of those 18 names in `chars` and `bot_pool`. An empty result means none of the names are already used.

All 18 are Tarutaru, 9 male (race 5) and 9 female (race 6). The generator was run here without `new-bots-500.sql` in this folder. The 18 names were then checked against `/home/cocien/src/server-grokbuild/modules/bots/new-bots-500.sql` and the Keystone and Yamato SQL in this folder. No overlap.

| Name | Job | Role |
| --- | --- | --- |
| Ganegane | PLD 7 | tank |
| Mugamuga | NIN 13 | tank |
| Tiyotiyo | WAR 1 | tank |
| Dipudapu | WHM 3 | healer |
| Yayabuku | WHM 3 | healer |
| Rarawape | WHM 3 | healer |
| Kokutuku | RDM 5 | support |
| Fubipubi | BRD 10 | support |
| Sasanopo | COR 17 | support |
| Dozumizu | MNK 2 | damage |
| Bitugatu | BLM 4 | damage |
| Dipadapa | THF 6 | damage |
| Woramara | DRK 8 | damage |
| Sosopune | BST 9 | damage |
| Titinamu | RNG 11 | damage |
| Kogukogu | SAM 12 | damage |
| Tepetepe | DRG 14 | damage |
| Diyoyoyo | SMN 15 | damage |

That is 3 tanks, 3 WHM, 3 support, 9 damage.

## Switches off

Every gate checks the cohort switch first. With `WINDY_BOTS` off, no Famiglia shell is created, there is no Famiglia census, the voice is not sent, and the 18 stay offline. They are not logged in as pool bots (`bot_module.cpp:794-798` and the pool candidate skip `entry.cohort >= 2` at `bot_module.cpp:1421`). `flagKeyBots` cannot turn a 3 into a 1.

With `KEY_BOTS` and `JP_BOTS` off as well, placement, parties, Sky, Sea, Dynamis, and the alliance rewrite match the tree before this job. Home-city placement and the idle walk run only while that cohort's switch is on. Existing `key_bot` values stay where they are.

Keystone and Yamato with their switches on keep the old login order, the old census lines, the old linkshell colors, Yamato's Japanese gate, and Keystone's session rotation. The new part is the home city: Keystone meets in Bastok Markets, Yamato in Southern San d'Oria.

## What was not confirmed

This tree was not compiled. The manager compiles it.
