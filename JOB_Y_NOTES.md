# Job Y notes

Parties with `CAMP_TABLE` on pick a row from `bots::camps::kCamps` for the party's average level, stand near a cluster of that row's targets, pull those first, and leave when the average passes the row's `hi` or the targets thin out. `CAMP_TABLE` false leaves the old `findCamps` / average+3 path as it was.

`bot_camps_data.h` was not edited. The live settings file on the server is not in this folder. Copy the two new keys from `settings/bots.lua.example` into the server's `settings/bots.lua`. A missing `CAMP_TABLE` reads as false (and logs a settings lookup error), so the table stays off until that key is present.

## What changed

- `settings/bots.lua.example:25-26` — `CAMP_TABLE = true`, `CAMP_MOVE_CHECK_SECONDS = 60`.
- `bots.h:405-407` — `partiesCamping`, `tableCampActive`, `campPreferredMob`.
- `bots.h:450` — `afterEra` is now callable from the camp picker.
- `bots.h:482-483` — `isMoveOnLine`, `takeMoveOffer`.
- `bot_world.cpp:32-36` — `afterEra` moved out of the private namespace. Same Abyssea list and `zone >= 256` check `findCamps` already used.
- `bot_ai.cpp:962-987` — per-leader table state (row, sightings, offer, pinned next camp).
- `bot_ai.cpp:1208-1244` — template-name match.
- `bot_ai.cpp:1247-1254` — a live normal mob at average+1..+5 whose name matches the row.
- `bot_ai.cpp:1302-1306` — zone is local when `GetZone` returns it, or lazy-load says this process manages it.
- `bot_ai.cpp:1309-1379` — camp spot: densest group within 40 yalms, then `spotNear` 5–25 yalms off the middle.
- `bot_ai.cpp:1382-1481` — score and pick. Fewest other parties in the zone (`partiesCamping`), then a middle `(lo+hi)/2` just above the average, then same zone / Job V neighbour / anywhere. One of the two best, at random.
- `bot_ai.cpp:1507-1578` — move-on check. After each fight, and at most once per `CAMP_MOVE_CHECK_SECONDS` otherwise. Bot party says it is leaving and walks. A party with a real player is only offered the move.
- `bot_ai.cpp:1581-1713` — `startHeadOut` uses the table first and falls back to `pickPartyCamp`. Log line is at `1694`.
- `bot_ai.cpp:2164-2209` — pull preference and accepting "let's go" / "move".
- `bot_ai.cpp:2211-2269` — the table row is dropped on logout, disband, and a new recruit, and follows the leader id when the lead moves (`2374`).
- `bot_ai.cpp:2863` — if the player has already left and the party is due to move, it is not broken up.
- `bot_ai.cpp:3100-3111` — the old average+3 depart runs only when `CAMP_TABLE` is false, or when this camp came from the `findCamps` fallback.
- `bot_pull.cpp:655-703` — on a table camp, `pickTarget` tries matching targets first. `pullable` is unchanged (claim, NM type, distance, level gap, player leeway, links still only a preference for a mob standing alone).
- `bot_pull.cpp:1290-1301` — count of other parties' pulls in a zone.
- `bot_orders.cpp:303-315` — "let's go" and "move" (not "let's go camp", which is still head-out, and not a line that says don't or stop).
- `bot_chat.cpp:1302-1305` — a real player's accept is taken before the model, so it does not also become "follow".

The band still recentres in `startHeadOut` (`rec->center` from the current average). Travel is the existing head-out walk.

## How a template name matches a live mob

`InsertMobs` in the server sets:

- `CMobEntity::name` from the spawn's script. The script defaults to the template key and is often written as the key with the variant suffix removed (`Ghoul_blm` spawns as script `Ghoul`).
- `CMobEntity::packetName` from the template's `display_name`, or the template key when `display_name` is omitted (`Ghoul_blm` keeps packet name `Ghoul_blm`; `Goblin_Digger_far` is `display_name: Goblin_Digger`).
- `m_Family` from the species' family. Every goblin shares a family. It is not the template.
- `m_Pool` is the template's pool id. The camp table has names, not ids, so the pool id is not the match key.
- `spawnSlot` is a mutually exclusive respawn group. It is not the template.

`matchesToken` (`bot_ai.cpp:1208`):

1. Packet name or script equals the template token. This is how `Ghoul_blm` and `Ghoul_war` stay distinct: the packet name is still the full key, and the shared script `Ghoul` is not used on its own.
2. Otherwise, only when packet name and script are the same non-empty base `B` and the token is `B` plus `_` plus a suffix. That is `Goblin_Digger_far`, `Greater_Pugil_KT_GM`, `Bigclaw_aggro`, `Shoal_Pugil_3608`, `Strolling_Sapling_LTP_KH`, and the other rows whose yaml rewrote both strings to the base.

Camp spots and the "seen alive" count also require `m_Type == Normal`, no pet master, alive, and spawned. Pulls still go through `pullable`, which rejects non-normal mobs on its own.

### What does not match, and the gaps

- Family, spawn slot, and pool id are not compared.
- A script of `Ghoul` does not match both `Ghoul_blm` and `Ghoul_war`. Only the packet name, which still carries the job suffix, does.
- When both strings were rewritten to the same base, every suffix of that base matches. `Shoal_Pugil_6780` matches a target of `Shoal_Pugil_3608`. `Chigoe` matches `Chigoe_Small`. `Assassin_Fly` and `Assassin_Fly_Large` match each other. Where both are in the same camp's target list (`Assassin_Fly` / `Assassin_Fly_Large`, `Wamouracampa` / `Wamouracampa_Small`, `Friars_Lantern` / `Friars_Lantern_Grow`) that is the right mob either way. A sibling that is not listed is also pulled if its display and script collapsed to the same base.
- `_2` / `_3` pools (`Goblin_Leecher_2` with `display_name: Goblin_Leecher`) match the unsuffixed target. They are the same monster on a second pool.
- Fished and NM templates often share the display name (`Thickshell_fished`, `Bloodsucker_NM`). They are skipped because their type is not `Normal`, same as `findCamps` and `pullable`.
- A script that renames the mob at spawn (`packetName` / `name` overwritten in Lua) will miss.
- Names are compared as stored, underscores included, case-sensitive. `prettyName` (spaces) is only for the chat and log zone text.
- Hyphens are part of the name (`Will-o-the-Wisp`, `Young_Opo-opo`), not a suffix.

## Test plan (M1RV)

Put `CAMP_TABLE = true` and `CAMP_MOVE_CHECK_SECONDS = 60` in the server's `settings/bots.lua` and restart. Fill a bot party (or say "head out") from a city, with no other bot party already camped. The leader is a bot. Expect one info line:

`bots: party <leader> camps at <zone> for level <L> (table <lo>-<hi>, <n> targets in range)`

`<n>` is how many live normal targets in that zone were level L+1..L+5 at the moment of the pick. The zone is one of the two best rows that actually had such a mob, chosen at random. Score order is: fewer other parties already in the zone, then a camp middle just above L, then same zone, then a Job V neighbour city, then table order. Another party already camping in the winning zone (it has a pull there) can push this party to the next row.

From a city, with every covering camp having mobs in range, expect one of:

| Average | Log zone (one of these two) | Table range |
| --- | --- | --- |
| 10 | Buburimu Peninsula, or La Theine Plateau | 10-19, or 6-15 |
| 20 | Korroloka Tunnel, or Jugner Forest | 18-27, or 13-22 |
| 35 | Crawlers Nest, or Garlaige Citadel | both 35-44 |
| 55 | The Boyahda Tree, or Bostaunieux Oubliette | 55-64, or 51-60 |
| 70 | Mount Zhayolm, or Aydeewa Subterrane | both 66-75 |

Standing in the camp zone itself, or in Konschtat / Tahrongi / Halvung, can swap the second name for that zone because same-zone is the last tiebreak. A level with no covering row (under 6, or above every `hi`) or whose targets are all dead logs the old `no camp to head to` / `heading to camp in zone` lines and does not print `table`.

There is also the old `heading to camp in zone` line beside the table line. The puller's "Pulling ..." lines should name mobs from that row, at about L+1..L+5, while anything the old rules allow is still used when none of those are pullable.

### Force a move-on

1. Read `hi` from the table log. Raise the party until the average is above that `hi`. Finish the fight and let everyone reach at least 50% HP and 50% MP (they already rest on the usual lines).
2. On the tick the fight ends, or within 60 seconds, a bot-only party says `We've outgrown this place, heading to <zone>.` and the next table log names a different row. The current row is excluded.
3. With a real player in the party, the leader says `We could move to <zone> now.` once and stays. A player saying `let's go` or `move` (not `let's go camp`, which was already head-out) starts the walk and the heading line. `don't move` does not.
4. If that player leaves while the offer is up, the bots move on their own after the existing 20 second grace and the party is not broken up. If the player leaves before the camp is outgrown, the party still breaks up as before.
5. The other trigger, without leveling: stay inside the row's range, but leave fewer than two matching targets alive at L+1..L+5 for five minutes (kill them and don't let two respawn). The next fight ending, or the 60 second check, then moves them.
6. `CAMP_TABLE = false` and a restart: no `table` log, and they move when the average is 3 above the average they left town with, as before.

## Assumptions

Not checked against a running `freetail-server`, and not checked by building this module:

- `GetMLevel` on a spawned mob is the level rolled for this life. Unspawned and dead mobs are ignored. Nothing confirmed about when that level is rolled versus `m_minLevel` / `m_maxLevel`.
- No Lua spawn script in the camp zones was read to see if it replaces `name` or `packetName` after `InsertMobs`.
- `m_Type == Normal` is used the same way as `findCamps`. Whether any camp target is `Normal` combined with another flag bit was not checked mob by mob.
- Fished and NM skips are from the yaml `type:` values sampled while comparing names (`Thickshell_fished`, `Bloodsucker_NM`, and the collision list). Not every fished sibling of every target was opened.
- Zone-local is `zoneutils::GetZone` plus, when lazy load is on, `GetManagedZones`. `IsZoneAssignedToThisProcess` needs a map IPP this module does not hold. Job W split mode was not in this branch. An unloaded managed zone has no mobs, so it is not chosen.
- `GetManagedZones` hits the database in lazy mode. It runs on a camp pick, not every tick. That cost was not measured.
- Navmesh `spotNear` failing and returning the centroid was not tried per zone.
- Party `members` for the 50% HP/MP gate is the same list `averageLevel` uses. Trusts were not checked as party members.
- The 20 second player-left grace and the breakup packet were not exercised. The keep-the-party change only applies when a move is already due.
- Leader logout clears the table row (`dropOuting` / `dropRecruit`). A party that survives that logout was not followed.
- `settings::get` on a missing key returns the type's default and logs an error. Seen in `settings.h`, not on a running map.
- Client display of underscores versus spaces was not checked. Matching uses the strings on the entity.
- No camp zone's full `mobs.yaml` was diffed by hand. The suffix list came from parsing templates, `display_name`, and `script` for the 37 camp zones against `kCamps`.
