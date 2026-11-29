# Job PB2 notes

No new switch. Every bot party uses one rule.

A stranger (a `/seek` player, an LFM shout, a Harem claim tell, a bot yanked in from another zone) is asked only when the party's band is 10 or higher and the zone is that band's gathering spot or one of its camp-table rows. The six starter fields and the three nations' cities (zone ids 230–242) are never that. Below 10 the party fills from group mates already in the zone. A real player's party is left where that player put it. A player who asks in chat is still invited the way they were.

The band is PB's table (`partyMeetFor` in `bot_ai.cpp`): Selbina and Valkurm from 10, Mhaura and Buburimu for Windurst at 12–17, Lower Jeuno from 18, Whitegate from 65. Camps are `camps::kCamps`, minus the starter fields and the three solo plateaus (102, 108, 117).

## The rule

| Helper | Where | What it decides |
| --- | --- | --- |
| `partyQuietZone` | `bot_ai.cpp:9952` | Starter fields, or a zone id from 230 to 242. |
| `partyBandCenter` | `bot_ai.cpp:9962` | Recruit-row centre, unless that centre is still under 10 and the party has since reached 10, in which case the party's average. |
| `partyBandRange` | `bot_ai.cpp:10000` area (`partyBandRange`) | Centre ± `PARTY_LEVEL_SPREAD`, clamped to 1–75. Same window as the old LFM line. |
| `partyCampMatches` | `bot_ai.cpp:10007` | A `kCamps` row whose lo/hi contains the level. Starter fields and 102/108/117 never match. |
| `partyStrangerZone` | `bot_ai.cpp` `partyStrangerZone` | False under 10 or in a quiet zone. Otherwise the nation's own town and doors (`partyMeetFor` with an empty `here`), or a camp row. The "already standing here" stay applies only when the zone is the leader's own zone. Where the party itself may stand. |
| `partySeekerZone` | `bot_ai.cpp` `partySeekerZone` | A `/seek` player. Same under-10 and quiet-zone checks, and the leader must pass `partyStrangerZone`. The player's zone has to be this row's `meetTown`, `meetDoor`, or `meetDoor2`, or `rec->zone` once a camp is picked. Another camp row for the band is not enough. No row: the player has to be in the leader's zone. |
| `holdPartyToBand` | `bot_ai.cpp` `holdPartyToBand` | A bot-only party at 10+ that is not already in a stranger zone gets its recruit row pointed at the band's town. Also writes the new centre when a sub-10 party has reached the band. Does not run for a real player's party, a head-out, a farm, an errand, or a Harem hunt in progress. Does not create a recruit row. |

## Recruit paths

| Path | Rule now | Where |
| --- | --- | --- |
| `askSeekers` tell and the decision to queue the invite | `partySeekerZone`: the player is in this party's meet town, a door, or its camp, and the leader is in a stranger zone. Quiet zones and bands under 10 never qualify. | `bot_module.cpp` `askSeekers` |
| Tell text | Band is `partyBandRange(partyBandCenter)` (a party that formed at 8 and is now 10 says `7-13`). Place is `prettyName` of the leader's zone name. | `bot_module.cpp` `askSeekers` |
| `sendDueInvites` | The same `partySeekerZone` check, so a tell that was legal cannot invite after the party has left or the player has. | `bot_module.cpp` `sendDueInvites` |
| `formParties` far invite | Below 10, no yank from another zone. From 10, city groups use the same meet zones as the pool. An idle bot in a starter zone is not invited. | `bot_module.cpp:3074` |
| Who gets scanned | A full walk of online bots only for a cohort party still under 10. Everyone else is looked up in the camp zone and the meet zones. | `bot_module.cpp:3103` |
| Party standing in the wrong zone | At 10+ and not in a stranger zone: `holdPartyToBand`, and no invite this pass. Skipped when the party holds a real player, or the leader is on a farm or an errand. Those still invite. | `bot_module.cpp` `formParties` |
| Seeding a new party | Pool bots, and any bot at level 10 or higher (Harem, Keystone, Yamato, Famiglia included), walk to the band town before they can be seeded. A bot already on a mission, hourglass, or bag errand is not sent. Below 10 a cohort still meets in its home city. | `bot_module.cpp` `formParties` |
| Cohort cluster outside the home city | Kept only when someone is level 10+. Bots under 10 are dropped from that cluster before a leader is chosen, so a level-8 tank cannot open the party. | `bot_module.cpp:3337` |
| Recruiting log | Prints `partyBandRange` of the leader's level. | `bot_module.cpp:3411` |
| LFM shout | Shouted only when the leader's zone passes `partyStrangerZone`. The line is `lfmLine` of `partyBandCenter`, so the band matches the gate. | `bot_chat.cpp` shout, `bot_module.cpp` `lfmLine` |
| Harem claim tells (`askPlayers`) | Returns immediately unless the leader is in a stranger zone. Each player is told only in a stranger zone for that band. | `bot_harem.cpp:545`, `bot_harem.cpp:583` |
| Chat "want a party" | Unchanged. A player who asks, or who is already partied with the bot, is invited from `bot_chat.cpp:2410` (and the nearby follow-ups at 2474 and 2496). That path does not go through `dueInvites`. | `bot_chat.cpp:2410` |

## Camp paths

| Path | Rule now | Where |
| --- | --- | --- |
| `startHeadOut` | At an average of 10 or higher, a table camp has to be a `partyCampMatches` row. A findCamps fallback (table off, or no row) is any zone `partyCampZone` allows that is not quiet. A farm or an errand is not checked. | `bot_ai.cpp` `startHeadOut` |
| `autoCamp` | A bot-only party at 10+ does not pitch camp outside a stranger zone. An existing pull there is broken. A real player's party, a farm, and an errand are not touched. | `bot_pull.cpp` `autoCamp` |
| Harem NM pick | From `partyBandCenter` 10, an NM whose zone is not a stranger zone (Bigmouth Billy in East Ronfaure, and the other starter-zone lotteries) is skipped. The same rounding as the recruit gate, so five level 10s and a level 9 count as 10. | `bot_harem.cpp` `pickIndex` |
| Harem, nothing to hunt | From `partyBandCenter` 10 the party is not walked home to Jeuno. The band town owns the walk. Below 10 the home walk remains. | `bot_harem.cpp` `haremSteer` |
| Harem hunt already chosen | If the NM zone is not a stranger zone, the hunt is dropped so the party can be pointed at the town. A legal hunt still sets the recruit zone to the NM zone. `holdPartyToBand` does not overwrite that zone while the hunt is leading. | `bot_harem.cpp` `haremSteer`, `bot_ai.cpp` `holdPartyToBand` |
| `think`, Harem camp flag | While the party's leader has a hunt, Harem still owns the tick, followers included. When it does not, `haremHunt` and `haremCamp` are cleared so `startHeadOut` and `autoCamp` run. The tick the party drops keeps `haremCamp`, so a leftover head-out is not walked. | `bot_ai.cpp` `think` |
| `think`, after head-out | The leader of a bot party is passed through `holdPartyToBand`. The existing yank then zones them. It does not run while `returnUntil` is set. | `bot_ai.cpp:15314` |
| Unpartied cohort, level 10+ | `soloOutsideGather` no longer returns early for every cohort. Below 10 they still solo in the starter areas. From 10 they use the same gather-zone check as the pool. | `bot_ai.cpp:6366` |
| Diary, both join lines | `joined a party with NAME (lo-hi, zone)`. Band is `partyBandRange`. Place is the zone they are standing in. | `bot_ai.cpp:13295`, `bot_ai.cpp:14165` |

## East Ronfaure and West Ronfaure

The tell already named the leader's zone: `prettyName(PLeader->loc.zone->getName())`. `prettyName` only turns the zone's own name into words. It does not look at the player's zone, and it does not swap East and West. Zone 100 is West Ronfaure and 101 is East Ronfaure (`kStartingAreas` in `bot_world.cpp`).

So the 22:18 line "in east ronfaure" means Peggy's entity was in East Ronfaure when the tell was built. The old `askSeekers` set `here = true` for every cohort party, so the player did not have to be in that zone. Cocien could be in West Ronfaure (100) and still be told and invited. Bigmouth Billy is the first Harem NM that fits a level-10 party, and that row is zone 101, "east ronfaure" (`bot_harem_data.h`). `haremSteer` copies the NM zone onto the recruit row, which is how that party was standing in East Ronfaure at all.

Both zones are quiet now. A party there does not tell, invite, or shout, and a level-10 Harem party does not pick that NM.

## Test

A level-10 Harem bot standing near a real player in East Ronfaure (or West Ronfaure) sends no tell, no party invite, and no LFM shout. The same party in Selbina can: the tell and the shout both say `7-13`, and the tell names Selbina.

## Self-review

Reviewed the uncommitted diff in place, and with the bot-reviewer checklist. Fixed before the rebuild:

| Severity | Location | What was wrong | What it does now |
| --- | --- | --- | --- |
| important | `bot_ai.cpp:3971` | A full party could be walked to a fallback camp the new rule rejects. On arrival, `think` cleared the head-out and `holdPartyToBand` sent them back to town the same tick. | Head-out at level 10+ only walks to a camp-table row for that level. Otherwise the recruit row stays on the gathering town. |
| important | `bot_ai.cpp:10024` | `partyStrangerZone` passed the zone under test into `partyMeetFor`, so the stay rule treated someone else's town as this party's gathering spot. A Sandoria party could tell a player standing in Mhaura. | The band is resolved with an empty `here`. The stay rule runs only for the leader's own zone. |
| important | `bot_module.cpp:3350` | Skipping the home-city gate because one bot was level 10+ left the under-10 bots in the seed. A level-8 tank could open the party in Selbina, and the centre stayed under 10 so nothing moved it. | Those under-10 bots are removed from that cluster before a leader is chosen. |
| important | `bot_ai.cpp:9962` | A party that formed at 8 and later reached 12 kept the stored centre. Every 10+ gate reads that centre, so they never left the starter zone and the shout kept the old band. | Once the average is 10 or higher, the centre is the level they are now, and `holdPartyToBand` writes it onto the row. |
| important | `bot_harem.cpp:545` | Claim tells were skipped in a quiet zone, but a leader standing in some other non-camp zone could still tell a player who was in Selbina. | The leader must be in a stranger zone too, same as `askSeekers`. |
| important | `bot_ai.cpp:9987` | The live average truncated. Five level-10s and a level 9 are 59/6 = 9, so a stored centre under 10 was kept and the party never left the city rules. `averageLevel` rounds that party to 10. | The live average uses the same rounding, `(sum + n / 2) / n`. |
| important | `bot_ai.cpp:3972` | Rejecting a fallback camp set the five-minute wait, then returned while the table stay was still `go`. That flag skips the wait, so the pick ran again every tick. | The reject erases the table stay, same as the empty-camp path, so the wait applies. |
| important | `bot_ai.cpp:10119` | A party with no recruit row took its band from the average, then `beginRecruit` stored the leader's own level. A 17 PLD with partners at 19–20 became a Selbina party on the next tick. | After `beginRecruit`, the stored centre is set to that band and the meet zones are applied again. |
| important | `bot_harem.cpp:1572` | Dropping an off-band hunt called `release`, which pointed the recruit row at the cohort home (Jeuno). The recruit yank then walked them off a camp the band still allows, including when a real player was in the party. | That drop clears the hunt and does not call `pointHome`. `holdPartyToBand` owns the walk. |

Also checked: no `stand` local, no `optional` compared with `nullptr`, no grant and no teleport, no real player's party is left or yanked, chat invites stay ungated, and the tell cannot format a null zone (`bot_module.cpp` continues when `loc.zone` is null).

## Review fixes

Checked each finding in `REVIEW_FINDINGS.md`. All ten are real. Two of them reverse a row in the self-review above: a findCamps fallback is no longer rejected, and `holdPartyToBand` no longer calls `beginRecruit`.

| Severity | Location | What was wrong | What it does now |
| --- | --- | --- | --- |
| important | `bot_ai.cpp` `think` | The hunt clear tested `haremLeading(bot.charId)`. Hunts are keyed by the leader, so every follower cleared `haremHunt` and `haremCamp` and then pulled or walked an old camp. | The clear tests the party leader's id. A null leader still clears. Followers keep the guards while that hunt is leading. |
| important | `bot_ai.cpp` `partySeekerZone`, `bot_module.cpp` `askSeekers` and `sendDueInvites` | `partyStrangerZone` treated any meet zone and any camp-table row for the band as the player's zone, so a party in Selbina told a `/seek` player standing in another level-10 camp. | The player's zone has to be this row's `meetTown`, `meetDoor`, or `meetDoor2`, or `rec->zone` once a camp is picked (`atCamp` or `campAvg > 0`, as before). Quiet zones and bands under 10 still fail, and the leader still has to be in a stranger zone. No row: the player has to be in the leader's own zone. The queued invite uses the same check. |
| important | `bot_module.cpp` `formParties` | `holdPartyToBand` returned at once for a real player's party, then the pass always `continue`d, so a bot-led party with a player in it never invited another bot outside a stranger zone. | That pass is skipped when `partyHoldsPlayer` or `withPlayer` is set. Same-zone and far invites still run. |
| important | `bot_pull.cpp` `autoCamp`, `bot_module.cpp` `formParties` | The camp break and the invite skip exempted a real player, not a farm or an errand. An EG farm in a zone with no camp row had its pull broken every call, and a mission party standing outside a stranger zone never refilled. | Both gates are skipped when `egFarm`, `egSit`, `mission`, `hourglass`, or `bag` is set, or the recruit row is a farm. |
| important | `bot_ai.cpp` `startHeadOut` | With the camp table off, `pickPartyCamp` returns a findCamps spot. The new check required a `kCamps` row, so the party was rejected and stayed in town. The same rejection hit the findCamps fallback when the table was on and no row covered the level. | A camp that came from the table still has to match a row. A findCamps spot is kept when `partyCampZone` allows it and the zone is not quiet. A farm or an errand is not checked. |
| important | `bot_harem.cpp` `pickIndex` and `haremSteer` | "Level 10 or higher" used `averageOf`, which truncates. Five level 10s and a level 9 are 9 there and 10 in `partyBandCenter`, so the hunt could pick a starter-zone NM while recruit pointed at Selbina. The home walks and the drop check used the same average. | Those four checks use `partyBandCenter >= 10`. `fitsLevel` still uses the truncated average for which NM fits the levels. |
| important | `bot_ai.cpp` `holdPartyToBand` | No hunt guard. `formParties` calls it every pass, including while a legal hunt is waiting to leave, and rewrote `rec->zone` to the band town. | Returns immediately when `haremLeading` is true for this leader. The NM zone stays on the row. |
| important | `bot_module.cpp` `formParties` seeding | City-group bots at level 10+ on a mission, hourglass, or bag errand were given `setPartyMeet` toward the band town. Pool errands already skipped the loop. The busy check did not include those three. | They count as busy, so `setPartyMeet` is not called. A meet already stored is cleared with `partyMeet.reset()`, which does not `endRoute` the errand. |
| pre_existing | `bot_ai.cpp` `holdPartyToBand` | A party with no recruit row got `beginRecruit`, which ignores `leaderCooling` and starts the short-party disband. | No row: return. The centre rewrite that followed `beginRecruit` is gone with it. |
| nit | `bot_module.cpp` `askSeekers`, `bot_chat.cpp` shout | The zone gate reads `partyBandCenter`. The tell used `offer.center` and the shout used `rec->center`, so a party that had just reached 10 still said `5-11`. | The tell, the shout, and `fitsBand` in `askSeekers` and `sendDueInvites` all use `partyBandCenter`. |

## Self-review (fix round)

Reviewed the uncommitted diff in place, and with the bot-reviewer checklist, after the review fixes above. Bugbot's one finding was dropped by its validator. The bot-reviewer found one real hole, and a follow-on of the band nit. Both are fixed.

| Severity | Location | What was wrong | What it does now |
| --- | --- | --- | --- |
| important | `bot_ai.cpp` `holdPartyToBand`, `bot_pull.cpp` `autoCamp`, `bot_module.cpp` `formParties` | A findCamps camp is allowed by `startHeadOut`, then `partyStrangerZone` is false because that zone has no `kCamps` row. The arrival tick clears `returnUntil` before `holdPartyToBand`, so the same tick pointed the row back at the town, `autoCamp` broke the pull, and `formParties` skipped invites. | `partyAtOwnCamp` is true when the party is standing in the camp it already picked, and that zone is not a starter field, a solo plateau, or a nation's city. Those three gates leave the party there. |
| nit | `bot_module.cpp` `askSeekers`, `sendDueInvites` | The tell text used `partyBandCenter`, but who was invited still used the stored centre. A party that formed under 10 and is with a player, on a hunt, or on an errand never gets that centre rewritten, so the line said `7-13` while the filter was still `5-11`. | `fitsBand` in both places uses `partyBandCenter`. |

Also checked: no `stand` local, no `optional` compared with `nullptr`, `partyAtOwnCamp` does not keep a pointer across a tick, no grant and no teleport, a real player's party is still not yanked, and a Harem hunt still returns before the camp stay is considered.

## Build

`build_worktree` on `/home/cocien/src/lsb-bots-job-pb2`. The review fixes, including the second pass, were in the tree before the rebuild copied it. Log `/home/cocien/src/grok-logs/build-lsb-bots-job-pb2.log`: every changed bot file compiled, `[29/30] Linking CXX executable src/map/RelWithDebInfo/xi_map` finished with no `error:` lines, and `xi_map` was written at 23:54. The wrapper process exited before it could print `BUILD OK`; the link itself completed.

## Review fixes, round 2 (Claude, 2026-11-29; Grok was cut off by the Cursor limit)
- `partySeekerZone`, the LFM shout (`bot_chat.cpp`) and Harem `askPlayers`: a leader at the camp this party picked (`partyAtOwnCamp`, including a findCamps spot with no `kCamps` row) counts as being at its camp, so camped parties still recruit `/seek` players there.
- `partySeekerZone` also accepts the live band's gathering town (`partyMeetFor(partyBandCenter)`), so a party that has grown past its stored band (and kept its row) still finds players where it now gathers.
- `partyAtOwnCamp` treats a row marked `atCamp` with no average (an alliance kept after its player left) as at its camp.
- `holdPartyToBand`: standing in a gathering zone with a row still pointing at a non-gathering zone (a dropped hunt's NM zone), it repoints the row here, so the recruit yank doesn't walk the party back out.
- `formParties`: walking out or back, or a Harem hunt leading, keeps inviting (`holdPartyToBand` leaves those alone).
- `startHeadOut`'s camp gate leaves a party with a real player alone.
