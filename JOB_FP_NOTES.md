# JOB_FP notes

Famiglia parties were leaving on the think after they formed, and a position save could still write a `pos_y` the `chars` column rejects. `settings/bots.lua` was not touched. Nothing was committed. The game was not launched. The server tree was not edited.

## Parties

`left the party` is `leaveOrBreakUp` with breakup false (`bot_ai.cpp:410`). That is `leaveParty`, including when the leader is the one who sends it. A leader who disbands logs `broke up the party` instead. The zone-loop drop already returns before that for Famiglia (`bot_ai.cpp:6647` and `bot_ai.cpp:7492`, both `windyBot`). A leader caught by the zone loop would have logged `broke up the party`. The hour's diary line is the other path.

The think is 400 ms. The add is processed, and the next think is the one that leaves. These three call `leaveParty` as soon as `PParty` is set, with no extra diary line:

- Hourglass, `bot_hourglass.cpp:514`, `:549`, and `:611`, from `onHourglass` (`bot_hourglass.cpp:774` is the new gate).
- Gobbiebag, `bot_bags.cpp:577`, from `onBags` (`bot_bags.cpp:786`).
- A job-unlock item, `bot_mission.cpp:4637` (`bot_mission.cpp:4611` is the new gate).

All three use `endgameBot`, which includes Famiglia while `WINDY_BOTS` is on. Keystone and Yamato parties stay because those bots are not still starting the errand. A new Famiglia bot is. The invitee can accept (`bot.hourglass` is not on the decline list), and the leader's next think sends `0x06F`. Sasanopo's diary is then `left the party`.

`holdsCohortParty` (`bot_ai.cpp:6911`) is true when another member of the same cohort is already in the party. Hourglass, bags, and the job-item fetch then wait (`kCheckGap`) and do not call `leaveParty`. A solo bot still walks the errand. The party is not pulled apart to start it.

Invites were every 4 seconds (`recruitInvited`, still `now + 4s` when there is someone new to ask). A name that was invited and did not accept is held for 10 minutes on a module map (`inviteCooling`), not on the recruit, so a new recruit does not ask them again. Accepting clears the hold. A different bot can still be asked on the 4 second clock.

## pos_y

`chars.pos_x`, `pos_y`, and `pos_z` are `float(7,3)`, about ±9999.999. `positionOk` (`bot_ai.cpp`, the ±100000 check) still allows a finite y between those two limits, and that UPDATE fails. The height comes from the navmesh: `moveAlongSurface` then `getPolyHeight` (`stepSafely`, `bot_ai.cpp:669`), `findClosestValidPoint` (`pathNear` `bot_ai.cpp:650`, `follow` `bot_ai.cpp:972`), and `findRandomPosition` (`spotNear`, `bot_world.cpp:251`). `FollowPath` then copies the waypoint y onto `loc.p` (`scrubPosition` after it, `bot_ai.cpp:720` and `:5538`). `placeAtHome` (`bot_world.cpp:428`) was copying `bot_pool.pos_y` with no check. `bot_pool.pos_y` is a plain float.

`charsPosOk` (`bot_ai.cpp:96`) is finite and inside ±9999.999. Navmesh points outside it are not stepped, warped, or returned from `spotNear`. A y `FollowPath` or `settle` already wrote is replaced (`ground` uses the home y only when that y is inside the column). The five saves do not write a bad value:

- `placeAt` (`bot_world.cpp:351`), caller `placeAt`
- `placeAtHome` (`bot_world.cpp:428`), caller `placeAtHome`
- origin rewrite (`bot_module.cpp:2455`), caller `home`
- handoff (`bot_module.cpp:2534`), caller `handoff`

`positionOk` is unchanged, so the wider walk check stays as it was.

## Log lines

- `bots: famiglia party <leader>: <names>` — a party of two or more, and it should still be there on later ticks. `Added <name> to <leader>'s party` should not be followed a think later by diary `left the party`.
- The same Famiglia name should not be invited again for 10 minutes after an invite they did not accept, including after that party ends and another leader starts recruiting. The server line is `<leader> sent party invite to <name>`. A name that joined can be asked again once they have left.
- `bots: <name> bad position <x> <y> <z> in <zone> from <caller>` once per bot per hour. Caller is `navmesh`, `unstuck`, `path`, `follow`, `ground`, `placeAt`, `placeAtHome`, `home`, or `handoff`.
- `Query Failed … Out of range value for column 'pos_y'` should stop. A bad y is not written.

## Review fixes

- `bot_mission.cpp` job-item gate: fixed. A cohort party that is waiting on the item drops an existing job trip, so follow can zone. A trip is kept while the bot is already changing zones.
- `bot_module.cpp` handoff: fixed. `keepPosition` uses `charsPosOk`, so a y between the column and ±100000 is replaced with the home point instead of failing the handoff on every pass.
- `bot_ai.cpp` `travel()`: fixed. The same `keepPosition` check, and the navmesh snaps in `bot_move.cpp` and `bot_route.cpp`, use `charsPosOk`, so a travel target is inside the column. `positionOk` itself is unchanged.
- `bot_ai.cpp` path walks: fixed. `scrubPosition` runs after the `FollowPath` calls in `wander` and `keepRange`. `moveToSpot` and `moveToward` already did.
- `bot_hourglass.cpp` cohort gate (and bags, job recruit): fixed. Recruit `eligible` and party seeding skip an hourglass, bag, or job trip (a job trip was already `candidate.mission`), and a bot-party invite is declined while one is active. Joining no longer releases the errand. A bot who is already in a cohort party still waits to start one, so the party is not broken to run it. The errand resumes when they are on their own.
- `bot_module.cpp` invite backoff: fixed. The 10 minute hold is a module map keyed by invitee name. It is set only after an invite goes out and is not accepted within 20 seconds, and `acceptInvite` clears it. `endRecruit` no longer drops it.
- `bot_hourglass.cpp` zone change (and `bot_bags.cpp`): fixed. While `Disappear` or `requestedZoneChange`, the cohort gate returns without `release`, so `endRoute` does not cut the hop.
- `bot_ai.cpp` `scrubPosition`: fixed. A bad axis is replaced from a navmesh point in the current zone, then from `bot.home` (the anchor stored for this visit), and from the profile home point only when that point's zone is the zone the bot is in. `settle` uses the same order for y.
