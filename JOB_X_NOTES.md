# Job X notes

Checked 2026-11-25 against `..\freetail-server`. Line numbers are that tree. Module lines are this folder for V and `..\lsb-bots-job-w` for W. Nothing was changed.

## V. Neighbour zone ids

No id is the wrong zone. `sql/zone_settings.sql` and `docs/ZoneIDs.txt` use the same numbers. There is no checked-in `data/enums/zone.h`; the C++ `xi::ZoneId` enumerators are not in this tree. The list in `bot_ai.cpp` `neighborZones` (1045-1051) matches the SQL names:

| id | zone_settings name |
| --- | --- |
| 230-233 | Southern_San_dOria, Northern_San_dOria, Port_San_dOria, Chateau_dOraguille |
| 100, 101, 102, 140 | West_Ronfaure, East_Ronfaure, La_Theine_Plateau, Ghelsba_Outpost |
| 234-237 | Bastok_Mines, Bastok_Markets, Port_Bastok, Metalworks |
| 106, 107, 108, 172, 109 | North_Gustaberg, South_Gustaberg, Konschtat_Highlands, Zeruhn_Mines, Pashhow_Marshlands |
| 238-242 | Windurst_Waters, Windurst_Walls, Port_Windurst, Windurst_Woods, Heavens_Tower |
| 115, 116, 117, 145, 192, 118 | West_Sarutabaruta, East_Sarutabaruta, Tahrongi_Canyon, Giddeus, Inner_Horutoto_Ruins, Buburimu_Peninsula |
| 243-246 | RuLude_Gardens, Upper_Jeuno, Lower_Jeuno, Port_Jeuno |
| 105, 110, 120, 119 | Batallia_Downs, Rolanberry_Fields, Sauromugue_Champaign, Meriphataud_Mountains |

Port Bastok (236) is the only city whose fourth id is not the same as the other three in its nation: 109 Pashhow_Marshlands, not 172 Zeruhn_Mines. 109 is Pashhow, not a mistyped Zeruhn. The note's "Gustaberg and Zeruhn" / "Sarutabaruta" shorthand leaves out 108, 109, 117, 118, 145, and 192. Those numbers are the zones named above.

## V. Party members, trusts, full, leader

**CONFIRMED.** `CParty::members` is `std::vector<CBattleEntity*>` (`src/map/party.h` 121). Trusts are stored on `CCharEntity::PTrusts`. `trustutils::SpawnTrust` (`src/map/utils/trustutils.cpp` 186) appends the trust there and calls `ReloadParty`. It does not `AddMember` the trust. `IsFull` (`party.cpp` 1334-1342) is `members.size() > 5`, or the `accounts_parties` count for that `partyid` if the in-memory list is smaller. `members.size() >= 6` is the same in-memory test.

`GetLeader` returns `CBattleEntity*` (`party.cpp` 778-780). For a player party the leader is a `CCharEntity`. The invite packet rejects anyone who is in a party and is not that leader (`src/map/packets/c2s/0x06e_group_solicit_req.cpp` 74, 155-158). A real player taking the lead is module state (`depart` / `departSoon` in `bot_ai.cpp`); the server does not store it.

## V. Cross-zone invite with targid 0

**CONFIRMED** on one map process, which is where this invite runs.

`GP_CLI_COMMAND_GROUP_SOLICIT_REQ` (`0x06e_group_solicit_req.cpp` 84-95): `ActIndex != 0` looks up that targid in the inviter's zone; `ActIndex == 0` calls `zoneutils::GetChar(inviteeCharId)`, which walks every loaded zone (`src/map/utils/zoneutils.cpp` 585-595). On a hit it sets `InvitePending` (`0x06e` 129-131). The bot does not wait for the S2C packet. `think` accepts when `InvitePending.entity.UniqueNo != 0` and the bot is unpartied (`bot_ai.cpp` 2428-2430).

The accept looks the inviter up with `GetCharFromWorld(charId, targId)` (`0x074_group_solicit_res.cpp` 53). That searches every loaded zone for a PC with that targid and that char id (`zoneutils.cpp` 567-582). The pending targid is the inviter's targid, not the 0 that was sent as the invitee's. Same-process, other zone: the invite is delivered and `AddMember(CCharEntity*)` runs (`0x074` 136).

If `GetChar` misses, the packet sends `ipc::PartyInvite` (`0x06e` 143-152). The other process sets `InvitePending` the same way (`src/map/ipc_client.cpp` 495-497), so the accept poll runs there too. The accept then cannot see the inviter, sends `ipc::PartyInviteResponse`, and the inviter's process inserts an `accounts_parties` row only (`party.cpp` `AddMember(uint32)` 681-716). The invitee is not in the in-memory party until a later `ReloadParty`.

## V. `requestedZoneChange` and the position `travel` passes

**CONFIRMED.** `travel` (`bot_ai.cpp` 1968-1975) sets `loc.p`, `loc.destination`, `status = Disappear`, `requestedZoneChange = true`.

`CZoneEntities::charTick` queues the character when `requestedZoneChange` is set (`src/map/zone_entities.cpp` 1954-1956). The zone-change pass (`2141-2190`) waits for `MapSession::canZoneOut` (`src/map/map_session.cpp` 46-48): loaded, and 3 seconds after game-ok (`src/map/map_constants.h` 83-86). A bot session never takes a real 0x00A, so `loginTime` and `gameOkTime` stay at the steady-clock epoch. `canZoneOut` is already true. Then `GetZoneIPP(loc.destination)` must be non-zero, `IsZoneReady` runs, and `charutils::SendToZone(PChar, loc.destination)` runs.

`SendToZone` (`src/map/utils/charutils.cpp` 6875-6888) writes `chars.pos_zone = loc.destination` and `pos_rot/pos_x/pos_y/pos_z = loc.p`. It then sets `requestedZoneChange` again, pushes the zone-out, and sets `Disappear` (6905-6911). `removeCharFromZone` (`7586-7591`) sets `BLOWFISH_PENDING_ZONE`. It deletes the party row only when `status == Shutdown` (`7633-7666`). `travel` does not set `Shutdown`.

Bot sessions are not in the map session container, so the network send that would `PChar.reset()` after 0x00B (`src/map/map_networking.cpp` 805-826) does not run. The next bot tick sees `BLOWFISH_PENDING_ZONE` and `enterZone` (`bot_module.cpp` 706-708). `LoadChar` reads `pos_zone` back into `loc.destination` and `pos_x/y/z` into `loc.p` (`charutils.cpp` 388-395). The 0x00A handler places them with `IncreaseZoneCounter` (`src/map/packets/c2s/0x00a_login.cpp` 83-111). `CharZoneIn` sets `loc.zone` and clears `loc.destination` (`src/map/zone.cpp` 1144-1145). It does not write `loc.p`.

`SaveCharPosition` (`charutils.cpp` 5323-5329) returns immediately while `status == Disappear` and never writes `pos_zone`. The persist batch position row (`src/map/persist_batch.cpp` 58-67) is x/y/z/rot/boundary only. Neither one puts them back in the old zone.

`IsZoneReady` returns true for a zone this process does not manage (`zoneutils.cpp` 1130-1133), and `SendToZone` still runs. On one process every zone is local, so that branch is the handoff case in W, not this `travel`.

## V. `GP_CLI_COMMAND_GROUP_BREAKUP`

**CONFIRMED** for every member still in `members` on this process.

The packet (`src/map/packets/c2s/0x070_group_breakup.cpp` 30-61) requires the sender to be the party leader, not in an event, and not in an alliance. It calls `DisbandParty()` (`playerInitiated` defaults true, `party.h` 85). `DisbandParty` (`party.cpp` 114-142) sets each member's `PParty` to null and runs `DELETE FROM accounts_parties WHERE charid = ?` for that member, then `delete this`. It does not `DELETE WHERE partyid = ?`.

A member already removed by `PopMember` is not in that loop, so their row stays. `PopMember` (`party.cpp` 441-490) only drops the in-memory pointer. On one process that happens when the character object is destroyed mid-zone, which is the gap between `enterZone` replacing `PChar` and the new character's `ReloadParty`. A breakup in that gap leaves the zoning character's row. A party that is all loaded is fully cleared, in memory and in `accounts_parties`.

`RemoveMember` (`party.cpp` 334) is the per-character delete. `removeCharFromZone` calls it only for `Status::Shutdown` (`charutils.cpp` 7633-7666).

## V. The rest of the assumption list

**`findCamps` window. CONFIRMED.** `bot_world.cpp` 143: normal mob, `m_minLevel + 1 >= level` (minimum at least `level - 1`), `m_maxLevel <= level + 2`. Zone mobs get those fields from the spawn's `MinLevel` / `MaxLevel` (`zoneutils.cpp` 309-310). A non-zero `NORMAL_MOB_MAX_LEVEL_RANGE_*` setting can only lower them (`zoneutils.cpp` 353-363). The mob tables themselves were not walked.

**Camp block. CONFIRMED.** `pulls[PLeader->id]` (`bot_pull.cpp` 885, 910). `campBlocked` (`1261-1274`) skips that leader, requires the same zone, and uses `distance < 40.0f`. `kCampDrift` is 20 (`bot_pull.cpp` 134). The server has no part in this.

**`GetZone` / `GetChar` / join log. CONFIRMED** for this process. `GetZone` (`zoneutils.cpp` 512-519) is `g_PZoneList` or null. `GetChar` / `GetCharByName` walk that list only. `joinedFrom` is set in `acceptInvite` (`bot_ai.cpp` 133) and read once for the join line (`2337-2341`). Neither `joinedFrom` nor `notedParty` is written to SQL.

**`isPoolChar`. CONFIRMED.** `bot_pool.cpp` 272-274: the id is in the pool set. A real player is not registered. Out-of-band uses that test (`bot_ai.cpp` around the leave). Invite span uses every `members` entry (`2473-2482`), players included.

**Band centre does not move. WRONG.** It is not a server rule. `beginRecruit` (`bot_ai.cpp` 1720) sets `center` to the leader's level. `startHeadOut` (`1215-1216`) then overwrites it with the party average every time a camp is picked, including a later camp. Replacements after the first head-out are centred on that average, not the original level.

If the frozen window is what was wanted, delete the assignment in `startHeadOut`:

```cpp
        rec->campAvg = static_cast<uint8>(average);
        rec->center  = static_cast<uint8>(std::clamp(average, 1, 75)); // delete this line
        rec->atCamp  = false;
```

**Disband timer. CONFIRMED.** `bot_module.cpp` 1090: disband only when `!atCamp && campAvg == 0` and `PARTY_RECRUIT_MINUTES > 0`. `startHeadOut` sets `campAvg` when the camp is picked (`bot_ai.cpp` 1215), so a party that has picked a camp does not hit that branch. `endRecruit` (`1728-1733`) sets the leader cooldown to `PARTY_RECRUIT_MINUTES` (or 1 if the setting is 0, which is not this path because 0 never disbands).

**`std::map::extract`. CONFIRMED.** The server builds as C++23 (`cmake/settings/CompilerSettings.cmake` 3). Node-handle `extract` / `insert` (`inserted`, `position`, `node`) and a mutable `node.key()` are in that standard. `recruitFor` (`bot_ai.cpp` 1832-1842) puts the node back on the old key when `inserted` is false.

**"let's go camp" / "ready". CONFIRMED.** Not a server rule. `isHeadOutLine` (`bot_orders.cpp` 286) matches `lets go camp` and `let's go camp`. Follow is a separate check (`182`) for `lets go` / `let's go`, and the head-out check is first (`177-180`). `ready` is the whole letter string (`290-299`): `ready`, `imready`, `wereready`, `readytogo`. `planOrder` (`341-343`) drops a head-out said by `isPoolChar`.

## W. Port, `config_`, `GetPort`

**CONFIRMED.** `CZone::config_` is `protected` (`src/map/zone.h` 284-289). There is no public getter. `GetPort` (`src/map/zone.cpp` 167-169) returns `m_zonePort`, loaded from `zone_settings.zoneport` (`415-430`). `enterZone` writes `PZone->GetIP()` and `PZone->GetPort()` into `accounts_sessions.server_addr` / `server_port` (`lsb-bots-job-w/bot_module.cpp` 1819-1821).

A zone is assigned with `GetZonesAssignedToThisProcess(config.ipp)` (`zoneutils.cpp` 1029, 1052): `WHERE ip = 0 OR (zoneip = ? AND zoneport = ?)` (`640-648`). The listen port is `config.ipp`'s port, or `network.MAP_PORT` when that port is 0 (`src/map/map_networking.cpp` 117). They are the same number when the operator set `--port` equal to `zoneport`. Two processes that share `zoneport` and differ only by IP are different to the server and the same to this module: `mapPort()` and `zonePort()` are the port alone (`bot_pool.cpp` 377-390). Handoff then sees `toPort == mapPort()` and does not send them. Split still turns on if the `(zoneip, zoneport)` count is greater than 1. Distinct ports are required for a handoff to fire.

If the loaded zones do not share one non-zero port, `prepareSplit` leaves `port_` at 0 (`bot_pool.cpp` 343-347) and `split_` stays false.

## W. Serving every zone, and `IPP(0, 0)`

**CONFIRMED.** `GetZonesAssignedToThisProcess` (`zoneutils.cpp` 640-658) binds `mapIPP.getIP()` first. `IPP(0, 0)` has ip 0 (`src/common/ipp.h` 88, `ipp.cpp` 60). `WHERE 0 = 0 OR ...` returns every `zone_settings.zoneid`. `prepareSplit` treats `localZones_.size() >= that count` as "this process serves every zone" (`bot_pool.cpp` 327-347) and then requires `endpoints > 1` and a single non-zero port. "Every saved bot happens to be in a local zone" is not that test. One endpoint, or ip 0 loading the full list, keeps `split_` false.

`localZones_` is `g_PZoneList` plus `GetManagedZones` (`bot_pool.cpp` 300-311). With lazy loading off, `GetManagedZones` is `g_PZoneList` again (`zoneutils.cpp` 1107-1113). With lazy loading on, it is `lazyLoad.managedZones`, the zones assigned to this process (`zoneutils.cpp` 1049-1053, 1098-1105), and their `zoneport` is read from `zone_settings` (`bot_pool.cpp` 314-324). `findCamps` walks `g_PZoneList` only (`bot_world.cpp` 133). An unloaded managed zone is local for the port and the handoff check, and it is not a camp until it is loaded.

`GetZone` is null when the id is not in `g_PZoneList` (`zoneutils.cpp` 512-519). Another process's zone is null here.

## W. `rowsAffected` and `preparedStmt`

**CONFIRMED.** `mysql_real_connect` is called with client flags `0` (`src/common/database/libmariadb/libmariadb_connection.cpp` 124). `CLIENT_FOUND_ROWS` is not set. `src/test/tests/database_tests.cpp` 732-734 states that an update which writes the stored value reports 0. `claimBot` (`bot_pool.cpp` 437-448) treats 0 as "already ours" and confirms with a SELECT. `claimArrival` (`588-591`) sets `handoff_zone` from the destination zone to 0, so a matched row changes even when `owner_port` was already this port.

`db::preparedStmt` for a fixed query takes `detail::CheckedQuery`, whose constructor is `consteval` from a string literal or a `Query` (`src/common/database/database.h` 115-133, 172-173). A runtime `std::string` does not compile there. The other overload is `db::selected()`, which checks the placeholder count at run time (`238-244`). The zone reads are the literals at `bot_pool.cpp` 412 and 422. No formatted query.

## W. Party row across a handoff

**WRONG.** `PopMember` does not delete `accounts_parties` (`party.cpp` 441-490). `RemoveMember` does (`334`), and `removeCharFromZone` calls it only for `Shutdown` (`charutils.cpp` 7633-7666). A handoff never sets `Shutdown` (`bot_module.cpp` 1900-1903). That part is right.

The row does not survive the session delete. `sql/accounts_parties.sql` 28-29:

```sql
FOREIGN KEY (`charid`) REFERENCES accounts_sessions(`charid`)
  ON DELETE CASCADE
```

`accounts_sessions.charid` is the primary key (`sql/accounts_sessions.sql` 37). `handoff` deletes that row (`bot_module.cpp` 1937) after `removeCharFromZone`. The cascade deletes the party row before `PChar.reset()`. The destructor then `PopMember`s an already-gone row (`char_entity.cpp` 343-346). `m_moghouseID == 0` does make `inMogHouse()` false (`char_entity.cpp` 847-857), so the destructor does send `PartyReload` when `loc.destination` is set (`327-340`). The arriving side still has nothing to reload.

The destination login is `BLOWFISH_WAITING`, so `enterZone` deletes the session again and inserts a new one (`bot_module.cpp` 1809-1826). That delete would cascade the party row even if the source had left it. `ReloadParty` (`charutils.cpp` 6552-6557) is an inner join of `accounts_sessions` to `accounts_parties`. With no party row, the character stays unpartied. `CharZoneIn` does request that reload (`zone.cpp` 1164); the join is why it does not put them back.

The real zone change does not delete the session. `SendToZone` updates `chars` and leaves `accounts_sessions` in place (`charutils.cpp` 6875-6911). `updateSession` only updates the existing row (`7709-7716`).

Smallest module change: keep the session row, and do not delete it on the arrival login.

In `handoff`, replace the delete with the destination's address. Do this after `PChar.reset()`, where the delete sits now:

```cpp
        const auto ipp = IPP(zoneutils::GetZoneIPP(zone));
        db::preparedStmt("UPDATE accounts_sessions SET server_addr = ?, server_port = ? WHERE charid = ?",
                         ipp.getIP(), ipp.getPort(), bot.charId);
```

In `enterZone`, the `loggingIn` branch has to update that row instead of deleting it. A normal login still has no session (`logout` deletes it, and `clearStaleState` already ran), so the insert stays:

```cpp
            const auto existing = db::preparedStmt("SELECT charid FROM accounts_sessions WHERE charid = ? LIMIT 1", bot.charId);
            const bool kept     = existing && existing->rowsCount() != 0;
            if (kept)
            {
                if (!db::preparedStmt("UPDATE accounts_sessions SET session_key = ?, server_addr = ?, server_port = ?, client_addr = 0, client_port = ? WHERE charid = ?",
                                      key, PZone->GetIP(), PZone->GetPort(), bot.session->client_ipp.getPort(), bot.charId))
                {
                    ShowErrorFmt("bots: could not create a session for {}", bot.name);
                    return false;
                }
            }
            else if (!db::preparedStmt("INSERT INTO accounts_sessions (accid, charid, session_key, server_addr, server_port, client_addr, client_port) "
                                      "VALUES (?, ?, ?, ?, ?, 0, ?)",
                                      bot.accId, bot.charId, key, PZone->GetIP(), PZone->GetPort(), bot.session->client_ipp.getPort()))
            {
                ShowErrorFmt("bots: could not create a session for {}", bot.name);
                return false;
            }
```

`ReloadParty` then sees the session and the party row. `PushMember` (`party.cpp` 750-752) sets `m_PLeader` from `PARTY_LEADER` in that row.

`accounts_parties` has no `server_port` (`accounts_parties.sql` 19-29). The split restart delete is by `owner_port` (`bot_pool.cpp` 608-611). Deleting `accounts_sessions` for this port (`605`) already cascades those party rows when the FK is present.

## W. Leader on the other process

**CONFIRMED.** `PopMember` sets `m_PLeader` to null when the destroyed character was the leader and does not pick another (`party.cpp` 456-458). The destructor calls it whenever `PParty` is set (`char_entity.cpp` 343-346). After that, `GetLeader()` is null. The wait is `kLeaderAway` (`lsb-bots-job-w/bot_ai.cpp` 98, 2615-2631): 60 seconds, and `leaveParty` only if not engaged. It does not call `travel`. A same-process zone replaces the character on the next bot tick and `ReloadParty` runs on `PostTick` (`char_entity.cpp` 1200-1204), which is under that wait. `follow` returns immediately when the leader pointer or `loc.zone` is null (`bot_ai.cpp` 421-425).

## W. The rest of the assumption list

**Handoff clock. CONFIRMED.** `handoff_at` is `system_clock` unix seconds (`bot_pool.cpp` 266-268). `expireHandoffs` (`529-535`) updates `WHERE handoff_zone <> 0 AND handoff_at < cutoff` and logs only when `rowsAffected() > 0`. The second process matches no row.

**Failed arrival. CONFIRMED** as module behaviour. `claimArrival` clears `handoff_zone` before `login` (`bot_module.cpp` 1962-1974). `enterZone` failing calls `logout(..., true)` (`732-734`), and `logout` calls `releaseBot` (`2044`). The position update already wrote the destination (`1906-1908`). Nothing puts the handoff row back, so the next login is the ordinary pool pass, not another handoff claim.

**`BOTS_PER_PLAYER_ZONE`. CONFIRMED.** No split of that setting in `bot_pool.cpp` or `bot_module.cpp`. `localOnlineCap` divides `MAX_ONLINE` only (`bot_pool.cpp` 393-407).

**Pre-upgrade party rows. CONFIRMED** as the statement that is executed. `clearStaleState` (`bot_pool.cpp` 608-611) deletes party rows where `owner_port` is this port, or `owner_port` is 0 and there is no session. A survivor with the other port, or with a session and a different `owner_port`, is not in that `WHERE`. With the FK above, a party row with no session cannot exist, so the `owner_port = 0 AND s.charid IS NULL` arm deletes nothing on a database that has the constraint. The `owner_port = this port` arm is also already done by the session delete's cascade.

**`GetChar` / `GetCharByName` on another process. CONFIRMED.** Both walk `g_PZoneList` only (`zoneutils.cpp` 554-565, 585-595). A character loaded on another process is null. Recruiting walks `online_` on this process.

**`autoCamp` null return. CONFIRMED.** `autoCamp` (`lsb-bots-job-w/bot_pull.cpp` 1213-1217) returns false when the leader pointer or `loc.zone` is null, before it reads `GetTypeMask`. The call site passes the bot being ticked, and only when `GetLeader() == PChar` (`bot_ai.cpp` 2913). `think` has already returned when `loc.zone` is null (`2162`). With a zone loaded, the camp decision is the rest of the function, as before.

## Other server calls

No other call in either tree is a missing function, a swapped argument, or a packet this server does not register.

Checked and left as they are: `GP_CLI_COMMAND_GROUP_SOLICIT_REQ` / `GROUP_SOLICIT_RES` / `GROUP_BREAKUP` / `GROUP_LEAVE` are registered (`src/map/packet_system.cpp` includes `0x06e`, `0x074`, `0x070`, `0x06f`). `CZone::GetPort`, `GetIP`, `zoneutils::GetZone`, `GetZoneIPP`, `GetZonesAssignedToThisProcess`, `GetManagedZones`, `charutils::SaveCharPosition`, `charutils::removeCharFromZone`, and `CCharEntity::m_moghouseID` all exist with the arity the module uses. `db::preparedStmt` calls in both trees pass literals or `db::selected(...)`.

`IsZoneReady` returning true for an unmanaged zone is the one server behaviour W already branches on: a zone change this process did not start still reaches `BLOWFISH_PENDING_ZONE`, and the bot tick hands it off when `zonePort` is a different non-zero port (`bot_module.cpp` 721-731). Same `zoneport` on two IPs skips that branch and `enterZone` fails closed (`GetZone` null). That is the port assumption above, not a second bug.

## Verdicts

| assumption | verdict | fix needed |
| --- | --- | --- |
| V neighbour ids 230-246 and the field ids in `neighborZones` | CONFIRMED | no |
| V `members` excludes trusts; `IsFull` is 6 | CONFIRMED | no |
| V `GetLeader` is a `CCharEntity` for a player party; only the leader invites | CONFIRMED | no |
| V cross-zone invite with targid 0 is delivered and the bot accepts | CONFIRMED | no |
| V `travel` / `requestedZoneChange` zones to `loc.destination` at `loc.p` | CONFIRMED | no |
| V `findCamps`: normal mobs, min at least level-1, max at most level+2 | CONFIRMED | no |
| V camp block is `pulls` by leader id, same zone, 40 yalms | CONFIRMED | no |
| V `GetZone` / `GetChar`; `joinedFrom` and `notedParty` are not saved | CONFIRMED | no |
| V `isPoolChar` is pool bots only; invite span includes players | CONFIRMED | no |
| V band centre stays on the leader's starting level | WRONG | yes |
| V disband only before a camp is picked; cooldown is `PARTY_RECRUIT_MINUTES` | CONFIRMED | no |
| V `std::map::extract` node handle | CONFIRMED | no |
| V breakup drops every loaded member, in memory and in `accounts_parties` | CONFIRMED | no |
| V "let's go camp" is head-out; "ready" is the whole line; a bot saying it does not send them | CONFIRMED | no |
| W port is `zone_settings.zoneport` / `GetPort()`, written to `server_port` | CONFIRMED | no |
| W `CZone::config_` is protected; mixed ports leave split off | CONFIRMED | no |
| W "every saved bot is local" is not the off switch | CONFIRMED | no |
| W `GetZonesAssignedToThisProcess(IPP(0, 0))` is every `zone_settings` row | CONFIRMED | no |
| W managed zones count as local; their port comes from SQL; camps are loaded zones | CONFIRMED | no |
| W `rowsAffected` is changed rows; `claimArrival` still counts | CONFIRMED | no |
| W `preparedStmt` literal / `CheckedQuery` consteval | CONFIRMED | no |
| W handoff keeps the `accounts_parties` row for `ReloadParty` | WRONG | yes |
| W `PopMember` nulls `m_PLeader` and does not assign a new one; 60s wait | CONFIRMED | no |
| W handoff expiry is unix time; only the updater logs | CONFIRMED | no |
| W a failed arrival releases the claim and does not retry the handoff row | CONFIRMED | no |
| W `BOTS_PER_PLAYER_ZONE` is not divided | CONFIRMED | no |
| W split start deletes this port's party rows and owner_port-0 rows with no session | CONFIRMED | no |
| W `GetChar` / `GetCharByName` are null for another process | CONFIRMED | no |
| W `autoCamp` returns false only when the leader has no zone | CONFIRMED | no |
