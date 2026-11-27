# JOB_KB notes

Keystone group, behind `KEY_BOTS` (default false). Work is only in this worktree. `settings/bots.lua` was not touched. Nothing was compiled here; the manager compiles. `python3 freetail/gen-key-bots-25.py` was run (text only, no database).

## Settings

`settings/bots.lua.example` lines 128-131, next to `ALLIANCE` / `DYNAMIS`:

- `KEY_BOTS = false`
- `KEY_BOTS_POOL = 50`
- `KEY_BOTS_ONLINE = 25`
- `KEY_LINKSHELL = 'Keystone'`

Read with `settingOr` in `bots.h` lines 92-109 (`keyBotsOn`, `keyBotsPool`, `keyBotsOnline`, `keyLinkshell`). A missing key uses that default. `keyRole` / `keyQuota` are `bots.h` lines 113-132: tank is WAR/PLD/NIN (role 0), healer is WHM (1), support is RDM/BRD/COR (2), everything else is damage (3). Quotas for a cap of 25 are 4 / 5 / 5 / 11. For 50 they are 8 / 10 / 10 / 22.

## Schema and the 25 rows

`bot_pool.cpp` `ensureSchema` (lines 182 and 199) adds `key_bot tinyint(1) unsigned NOT NULL DEFAULT 0` on `CREATE TABLE` and with `ALTER TABLE ... ADD COLUMN IF NOT EXISTS ... AFTER subjob`, the same style as `subjob`. `loadPool` selects `b.key_bot` into `PoolEntry.keyBot` (`bots.h` line 172, `bot_pool.cpp` around lines 248 and 255-263).

`freetail/new-bots-500.sql` has the same column on `CREATE` and the same two `ALTER`s, so an older table gains `key_bot` when dbtool reapplies that file. Its `INSERT` does not set the column, so existing rows stay 0, and `ON DUPLICATE KEY UPDATE name = name` still does not reset `charid`, `accid`, `personality`, or `key_bot`.

`freetail/gen-key-bots-25.py` uses seed 25 and paths next to the script (`os.path.dirname` of `__file__`). It reads names out of `freetail/new-bots-500.sql` (and `taken-names.txt` if that file is non-empty) and writes:

- `freetail/new-key-bots-25.sql` — `CREATE` plus both `ALTER`s, then 25 inserts with `key_bot = 1`, level 75, `ON DUPLICATE KEY UPDATE name = name`.
- `freetail/check-key-names.sql` — read-only `SELECT` of those 25 names in `chars` and `bot_pool`. Empty result means none of the names are already used.

All 25 are level 75. Races are 3 each of 1-8 plus one extra Hume (race 7). Faces cover 0-15, sizes cover 0-2, nations are San d'Oria 9 / Bastok 8 / Windurst 8. No name overlaps the 500.

| Name | Job | Role |
| --- | --- | --- |
| Celie | PLD 7 | tank |
| Jijilaru | PLD 7 | tank |
| Calon | NIN 13 | tank |
| Elelle | WAR 1 | tank |
| Chichiliru | WHM 3 | healer |
| Lulururu | WHM 3 | healer |
| Ririroko | WHM 3 | healer |
| Werdun | WHM 3 | healer |
| Nyyhe | WHM 3 | healer |
| Roggrim | RDM 5 | support |
| Kelett | RDM 5 | support |
| Brakor | BRD 10 | support |
| Vanri | BRD 10 | support |
| Romeval | COR 17 | support |
| Curion | BLU 16 | damage |
| Katia | SAM 12 | damage |
| Luette | DRK 8 | damage |
| Nininoru | SMN 15 | damage |
| Araude | THF 6 | damage |
| Shanhi | BST 9 | damage |
| Corus | RNG 11 | damage |
| Mimika | MNK 2 | damage |
| Yatah | DRG 14 | damage |
| Celielle | BLM 4 | damage |
| Pieaumont | DNC 19 | damage |

That is 4 tanks, 5 WHM, 5 support, 11 damage.

## Picking the other 25

`flagKeyBots` (`bot_pool.cpp` lines 676-793) runs once from `BotModule::OnInit` (`bot_module.cpp` lines 551-553) when `KEY_BOTS` is on, after `loadPool` and before linkshell setup. It counts rows already `key_bot = 1`. If that is already `KEY_BOTS_POOL`, it returns. It never clears a flag.

The shortfall is filled from rows that are not citizens (`citizenIds`) and not already flagged. Highest level first, name as the tie-break. The shortfall is split with `keyQuota`, so filling 25 more is another 4 / 5 / 5 and the rest damage. Damage picks the least-used damage job, then the higher level. If a role runs out, leftover slots take the highest level of any role. Each pick is one `UPDATE bot_pool SET key_bot = 1 WHERE name = ? AND key_bot = 0`, then `bots: key bot <name> (<job> <level>)` (`bot_pool.cpp` lines 784-792). Job text is the lowercase `jobColumns` name (`war`, `pld`, ...).

The 25 SQL rows already count, so a pool that has them and no other flags gets 25 more picks. Citizens are left as townsfolk.

## Online count and rotation

Still one scheduler. `tick` (`bot_module.cpp` around 763-870) splits the cap when `KEY_BOTS` is on:

- `poolTarget_` is the normal pool, capped by `localOnlineCap()` (the `MAX_ONLINE` / process share), and only over rows with `key_bot = 0`.
- `keyTarget_` is `min(KEY_BOTS_ONLINE, flagged rows)`.
- `drainTarget_` is the sum. An empty server (no real player, after the usual grace) still logs everyone out, key bots included. They come back when a player is around.

`loginNext` (`bot_module.cpp` lines 1261-1316) tries `loginKey` first while online key bots are under `keyTarget_`. One login per `LOGIN_INTERVAL`, same `placeAndLogin` / `claimBot` / `login` path as the pool. `login()` copies `keyBot` from `pool_` by char id (lines 2190-2193), including a handoff arrival whose temporary entry does not carry the flag. The pool candidate loop skips `key_bot` rows, so a key login does not take a `MAX_ONLINE` slot and a pool login does not take a key slot.

`loginKey` (`bot_module.cpp` lines 1162-1256) counts roles of key bots already online and logs in the role furthest under the 4 / 5 / 5 quota of `KEY_BOTS_ONLINE`. Ties keep tank, then healer, then support. It prefers someone within `partySpread() * 2` of the mean online key level, otherwise the highest level. If no key bot can log in and the pool side is already full, it does not steal a pool slot.

A key bot that logs out (session length `SESSION_MIN`/`SESSION_MAX`, rotate, or over-cap) leaves a hole. The next login interval fills it with an offline key bot, because the key side is checked before the pool. Over-cap (`classifyLogout` around line 2590) is per side: a key bot only counts against `keyTarget_`, a pool bot only against `poolTarget_`. A side that is over is logged out (a free non-citizen pool bot first) before either side logs someone in. Session end still requires the bot to be free (not in a party), same as today.

`balance` does not move key bots across zones and does not count them in the normal zone spread (`bot_module.cpp` around 2103, 2132-2159). `hasUnrested` (lines 2856-2860) keeps rest inside the key group, so a resting key bot is not woken just because a pool bot is still out.

EG farm (`bot_eg.cpp` line 627) returns false for a key bot while `KEY_BOTS` is on, so a level-75 key bot is not pulled into the free-75 farm and stays available for a Keystone party.

## Linkshell

`bot_linkshell.cpp`. Wanderers is unchanged (color `0xF5A3`, slot 1, even char ids, `offersPearls`). Keystone (color `0x3A7E`) is created with `RegisterNewLinkshell` only when `KEY_BOTS` is on and `KEY_LINKSHELL` is letters. An empty or invalid name turns that shell off and does not warn for an empty string.

`linkshellUpkeep` (from line 188): a key bot who is not already wearing Keystone gets a pearl through the same Lua `addLinkpearl` call Wanderers uses (`equip` false, so the script does not equip slot 2). The bot then equips it. If slot 1 is already Wanderers, Keystone goes in slot 2 (`SLOT_LINK2`, `AddOnlineMember` lsNum 2). Otherwise it goes in slot 1. `bindEquip` + `SaveCharEquip` on success, `DelOnlineMember` if the equip does not stick. Once equipped it stays; turning `KEY_BOTS` off does not strip pearls or clear `key_bot`.

A real player who asks for a pearl gets Keystone when the bot is a key bot already wearing it (`offersKeystone`, line 149). Otherwise the old Wanderers offer still applies.

Chat (`bot_chat.cpp` from line 1942): Wanderers keeps `nextLinkshell`. Keystone has its own `nextKeystone`, same `CHAT_LINKSHELL_MINUTES` gap, and only talks when a real player is in that shell (`keystonePlayers`). One bot speaks per shell per pass. If both shells fire on the same call, the Keystone speaker is not the bot who just spoke in Wanderers. Slot 2 speaks as `MESSAGE_LINKSHELL2` / client kind `Linkshell2` (`replyKind`, lines 249-250). Slot 1 stays linkshell 1.

## Alliance, Sky / Sea / Dynamis, parties

`OnIncomingPacket` (`bot_module.cpp` line 652): with `KEY_BOTS` on, an alliance packet aimed at a non-key bot is not rewritten into a party invite. `think` (`bot_ai.cpp` lines 6790-6808) declines it and logs `bots: <name> isn't a key bot` once per login (`keyDeclineNoted`, `bots.h` line 505). A key bot still follows today's `ALLIANCE` rules (accept when it leads a party and the inviter is a real player; rewrite to a party invite when `ALLIANCE` is off).

`refuseEvent` (`bot_ai.cpp` line 4626) and `followOrDynamis` (line 4970) stop a non-key bot from following into a Sky, Sea, or Dynamis zone while that switch is on. `approachDynamis` (line 4895) returns immediately for a non-key bot. Switch-off still uses the existing "waits outside" path. A key bot follows exactly as before.

Parties reuse `formParties` / `beginRecruit` (`bot_module.cpp` from line 1370). `sameSide` (line 1469) requires the same `keyBot` flag when `KEY_BOTS` is on. Real players are not pool characters, so they are never filtered out: a player invite is accepted, and `askSeekers` can still pull a real player into a short party. A key bot declines a party invite from a normal pool bot, and the other way around, with no extra log line (lines 6800-6808). Key clusters do not need a real player in the zone before they form. Role mix is the existing tank / healer / support pick, so a party of 6 takes a tank and a healer when the online key bots have them. Level bands are unchanged (`PARTY_LEVEL_SPREAD`), so the new 75s and lower flagged bots form separate parties. When a key party reaches 2 or more player characters, one line is logged per size: `bots: keystone party <leader>: <names>` (line 1401).

`BOT_PARTIES` still has to be on. This job does not run quests.

## Census

Startup, before anyone is online (`bot_module.cpp` lines 598-601): `bots: key bots: 0/<flagged> online, keystone 0 wearing`.

Then every 10 minutes, same cadence as the other census (`bot_module.cpp` around line 870): `bots: key bots: <online>/<flagged> online, keystone <n> wearing`. `<n>` is online key bots whose equipped linkshell is the Keystone shell (`wearsKeystone`).

## `KEY_BOTS` off

Every gate above checks `keyBotsOn()` first. Flags stay in the database. Pearls stay equipped. No Keystone shell is created. No key census. Alliance invites are rewritten the way they are today. Follow, Dynamis, parties, farm, login, and `MAX_ONLINE` ignore `key_bot`. A flagged row is an ordinary bot.

## M1RV test plan

1. Run `freetail/check-key-names.sql` on the test database. An empty result is safe. A row means that name is already in `chars` or `bot_pool`; do not apply until it is resolved.
2. Let dbtool apply `freetail/new-key-bots-25.sql` (and the `key_bot` alters in `new-bots-500.sql` if that file is in the same pass). Re-applying must not reset `charid`, `accid`, or `personality` on names that already exist.
3. Copy the generator and both SQL files into the server repo `modules/bots/` the same way the 500-bot files are copied. Set `KEY_BOTS = true` in the server's `settings/bots.lua` (not in this worktree). Leave `KEY_BOTS_POOL` at 50 and `KEY_BOTS_ONLINE` at 25. Turn `ALLIANCE`, `SKY` / `SEA` / `DYNAMIS`, and `BOT_PARTIES` on for the behavior checks.
4. Start the map server. Expect about 25 lines `bots: key bot <name> (<job> <level>)` for the picks (the SQL rows are already flagged and are not logged again), then `bots: key bots: 0/<flagged> online, keystone 0 wearing`. `flagged` should be 50 once the pool has 50 eligible rows.
5. With a real player online, 25 key bots should be online and 25 more flagged but offline. They should not reduce the normal pool's `MAX_ONLINE` count. Log one key bot out and another offline key bot should replace it on the login interval.
6. All 25 online key bots should be wearing a Keystone pearl (census `keystone 25 wearing` on the 10-minute line, or sooner if you inspect them). Even char ids who also wear Wanderers should have Keystone in the second linkshell slot. Asking a wearing key bot for a pearl should give Keystone. Linkshell chat should use one timer per shell.
7. Invite a non-key bot to an alliance. It should decline, once, with `bots: <name> isn't a key bot`, and it should not follow into Sky, Sea, or Dynamis. A key bot leading a party should accept the alliance and follow while those switches are on.
8. Key bots should party only with each other and with real players. Log lines look like `bots: keystone party <leader>: <names>`. A normal pool bot should not be in that party, and a key bot should not be recruited into a normal pool party.
9. Set `KEY_BOTS` back to false and restart. No new flags, no Keystone shell, no key census, alliance and parties behave as they did before this job. Existing `key_bot` values and pearls stay where they are.

## Reviewer changes (laptop, 2026-11-26)

1. `bot_module.cpp` ~1109: `zoneText(place.zone)` → `place->zone` (a compile error from the refactor).
2. Scheduler counts: `live` and `countOnline()` now count every `online_` entry, including bots still logging in, exactly like the old `online_.size()` check. Counting only spawned entities would start extra logins while some are loading, which changes behaviour with `KEY_BOTS` off.
3. The `freetail/` files (`gen-key-bots-25.py`, `new-key-bots-25.sql`, `check-key-names.sql`) go to the server repo's `modules/bots/`, not this fork (freetail-only, like `new-bots-500.sql`).
