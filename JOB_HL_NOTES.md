# Job HL notes

`settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## The zone loop

Davoi, Bostaunieux Oubliette, and Quicksand Caves are Harem NM zones in the 26–66 band (and the last two are also party camps). A party that has picked one of those, or whose recruit row still points there, is supposed to stay. Two walks did the opposite on the tick a zone-in clears `PParty`.

`accounts_parties` still has the row on that tick. `PChar->PParty` does not, until the party is loaded again. `recruitByLeader` is only the leader's own row, so a member looks free.

- Idle home, empty zone (`bot_ai.cpp:12466`, travel at `12482`, source `home`). HN hoisted this in front of the idle stand so a Harem bot outside Lower Jeuno could arrive. In an empty camp that same walk now fires on the zone-in gap. That is the half that makes HN worse: the old copy never ran there, because the idle stand returned first.
- Idle home, occupied zone (`bot_ai.cpp:12913`, travel at `12937`, source `home`). This is the walk the soak counted. A real player in the zone, or `ACTIVE_EVERYWHERE`, gets past the idle stand.
- Recruit yank (`bot_ai.cpp:12397`, source `recruit`). Once the party pointer is back, `rec->zone` is still the NM or the camp, and the member is sent out again.
- Hunt drop (`bot_harem.cpp:920` `releaseStale`, `stillLeads` at `778`). The same gap made `stillLeads` false. `release` calls `pointHome` (`553`), which points the recruit at Lower Jeuno and drops the hunt. The leader's next steer walks home with source `harem`, then picks and walks out again. That is the `(harem)` count. Members add `(home, recruit)`.

`keyAllianceGather` already refuses a bot with no party pointer. It did not send anyone home. The camp zone-change (`bot_ai.cpp:12511`) did not check `haremHunt`, so a head-out left over from before the party was a Harem party could still pull them off the NM.

## The fix

A cohort member is sent home only with nothing to do.

- Both home walks skip a party meet, a recruiter's pending invite, a live Harem hunt (`haremLeading`), and an `accounts_parties` row (`partyRowRecent`). The row holds only for two seconds after `enterZone` (`notePartyGap`), and only outside the meeting city. A hit is kept for two seconds. A miss is kept for one. A leftover row does not hold them, and a camp copy does not either unless `returnUntil` is still running. The occupied-zone walk still returns, so that member does not fall through into a solo camp.
- `stillLeads` stays true while the character is off every zone list (the session entity still has the party) and for two seconds after zone-in when the row still says this character leads, and leads the alliance when there is one (`partyRowLeads`). The hunt, the NM hold, and the recruit zone stay. The leader's next steer keeps walking the NM instead of `pointHome`.
- The camp zone-change and the in-zone camp walk do not run for a Harem party, including the tick `PParty` is null when the bot is `haremLeading` or the zone-in row is still there (`haremCamp`). `autoCamp` already had the `haremHunt` guard. `startHeadOut` already skips `haremHunt`.

A solo member who is not invited, not in a party row, and not on a camp still walks to the cohort city.

## A party picks and goes

`haremSteer` runs for the party leader (`bot_ai.cpp:12348`: `HAREM_NM`, `haremBot`, a party, `ownMove`, and `GetLeader() == PChar`). HN already seeds one party per cohort in the meeting city, so a Harem cluster in Lower Jeuno can `beginRecruit` without waiting on the pool. The zone-in drop was why that leader never kept a target: the hunt was released before the walk, and the members were pulled home.

`pickIndex` takes the first kind-0 row whose `lo`..`hi` meets the party average through average+5, whose zone is loaded, and whose mob has a real spot. For a band around 59–65 that is the Quicksand Caves and Bostaunieux Oubliette kind-0 rows (Sabotender Bailarin, Nussknacker, Arioch, Sewer Syrup, the Antican rows). Kind 1 is only kept when it is up or due inside 30 minutes. Kind 2 still needs `kingDue`, which stays false while era is off.

## Log lines

- `bots: <name> recruiting (band 59-65) in zone Lower Jeuno` — a Harem party is seeding in the meeting city.
- `bots: harem <leader> picks <nm> (<zone>)` — `pickIndex` chose that row (`bot_harem.cpp:1441`). Once per pick.
- `bots: harem <leader> hunts <nm> in <zone>` — the walk to that NM has started (`bot_harem.cpp:1551`). Once per hunt, after the ask wait. No real player in band means there is no `asks` line; this hunt line is the one that shows they went.
- `bots: harem <leader> no pick (<reason>)` — the leader has a party and the sweep found nothing. Once per leader per 10 minutes. `zone` means that NM's zone is not on this process. `no spot` means the zone is loaded and no listed mob has a position `travel` will accept.

## Review fixes

- `bot_ai.cpp` cohortHomeHeld: fixed. A party row holds the home walk only for the two seconds after `enterZone`. A leftover `accounts_parties` row no longer keeps the bot out of the home city, and `stillLeads` uses that same window.
- `bot_harem.cpp` stillLeads GetChar miss: fixed. A miss uses the session entity, so the leader and alliance checks still run while the character is between zone lists. A null party there, or in the zone-in window, requires `partyRowLeads`.
- `bot_ai.cpp` haremHunt camp guards: fixed. The camp zone change and the in-zone camp walk also skip a Harem bot who is `haremLeading`, or who has a party row inside the zone-in window, when `PParty` is null (`haremCamp`).
- `bot_ai.cpp` occupied-zone stopActivity: fixed. That branch stops a running activity again before the gathered and held checks, including a bot already in the home city.
- `bot_ai.cpp` partyRowRecent: fixed. A miss is cached for one second, the home walk only queries during the zone-in window, and `recruitNamed` caches a miss for one second so the invite scan is not every think.
- `bot_ai.cpp` returnCamp held: fixed. The occupied walk does not treat `returnCamp` as held while `returnUntil` is unset (that branch already requires it unset). The empty-zone walk no longer requires `!returnCamp` either, so a copy left after a raise does not skip the trip home.
- `bot_harem.cpp` stillLeads row: fixed. When `PParty` is null, the row counts only if `partyflag` has `PARTY_LEADER` and, in an alliance, `partyid == allianceid` (`partyRowLeads`).
