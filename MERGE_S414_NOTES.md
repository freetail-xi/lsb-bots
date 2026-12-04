# sync41.4 merge notes: ONYX (SAFE_SOLO_PICKS) onto MEET (sync41.3 base)

`git merge grok/job-onyx` into sync41-4 (= grok/job-meet 832122e). Merge base 1939bdd.
Conflicts: bot_ai.cpp (7 hunks), bot_shop.cpp (1 hunk). bots.h, settings/bots.lua.example,
bot_route.cpp, bot_solo_pick.h and tests/solo_pick_test.cc merged cleanly.

## bot_ai.cpp

1. **Includes** - both sides: `bot_meet.h`, `bot_wage.h`, `bot_solo_pick.h`.
2. **After `preySkipped` declaration** - HEAD's camp-claim helpers (clearPartyArrivalGrace,
   endReturnWindow, departRefused / noteDepartAsked / departRefusalCount /
   rememberDepartRefusal) kept in full, then ONYX's `deathLook()`. The shared closing `}`
   was the truncation hazard here: rememberDepartRefusal gets its own `}`, deathLook keeps its own.
3. **Before `crowdPick`** - HEAD had nothing; took ONYX's static_asserts and `unpartiedPreyOk`.
4. **pickLiveSoloSpot body** - HEAD's version (low-mage filter, `linkBeside`) with ONYX's
   `look, zoneId` passed to soloMob; signature already had ONYX's `const DeathLook& look = {}`.
5. **soloLoosePlace / pickSoloCamp signature** - HEAD's new `soloLoosePlace` kept and given
   `const DeathLook& look = {}`; its cluster snapshot calls `soloMob(..., look, zoneId)` (same
   as ONYX's pickSoloCamp live cluster; positions only, no name copies). pickSoloCamp takes
   ONYX's `look` parameter; its body (auto-merged from ONYX) differs from HEAD only by the look.
6. **runSolo, campSpotNext not free** - HEAD removed the old `else if pickLiveSoloSpot / held`
   chain in favour of the `else { soloRefuseAfter(...) == Repick ... }` block. Took HEAD; ONYX's
   `deathLook(PChar, tick)` added to the pickLiveSoloSpot call in that block.
7. **runSolo, dry-spot move** - took HEAD (`soloRefuseAfter` gate wrapping the pick); ONYX's
   `deathLook(PChar, tick)` added to the inner pickLiveSoloSpot call.

### Death book threaded through HEAD's other new camp-spot calls (non-conflicting lines)

- runSolo refusal-at-centre re-pick: `pickLiveSoloSpot(..., want, ..., deathLook(PChar, tick))`.
- runSolo refusal fallback: `soloLoosePlace(..., deathLook(PChar, tick))`.
- runSolo end-of-dry re-camp: `soloLoosePlace(..., deaths)` (same look as its pickSoloCamp).
- startSolo: `soloLoosePlace(..., deathLook(PChar, tick))` (same look as its pickSoloCamp).
- noteDeadCampMarks (a GM mark deleted under a solo bot; `activity == Solo` and
  `activityCamp < kCamps.size()`, so blue - activityCamp 0xFFFF - is excluded):
  `pickLiveSoloSpot(..., deathLook(PChar, timer::now()))`. **Judgement call**: it is the next
  spot of the same plain solo hunt, so it gets the book like ONYX's runSolo spot moves (avoids
  the chooser/hunter mismatch). No tick parameter there, hence `timer::now()`.
- Not threaded: startSeeking's pickSoloCamp (ONYX: seeking is not a solo fight), freeSoloCamp
  (activity weights, unchanged in ONYX), farm/blue/supply paths.

### Pick cap

Gap selection matches ONYX one-to-one after the merge (soloPreyOf, huntCamp, runSolo, runBlue use
soloPickGaps; blueBestDen / startSolo / startSeeking use `usesPickCap(...) ? soloPickGaps :
soloGaps`; weights, farm, gausebit, canFarmItem, farmSupplyZone keep soloGaps). HEAD's new
callers of soloPreyOf (refusal re-pick, loose place, noteDeadCampMarks) therefore get the
capped window automatically.

### Switch off == HEAD

deathLook returns `on=false` when SAFE_SOLO_PICKS is off (or partied), soloMob's book check is
`look.on && ...`, and soloPickGaps / charmedPickHi / crowdPickHi / huntToughest / unpartiedPreyOk
return the uncapped values when off, so every changed call above reduces to HEAD's call.

## bot_shop.cpp

releaseShop stop line: kept HEAD's ShopLogFacts / shopLogChoice version plus its wage cleanup.
ONYX's side was only the older "stops shopping: bought/sold/didn't buy" text, which HEAD's
version supersedes (it produces the same words with the wage off). bot_shop.cpp is identical to HEAD.

## Checks

- tests/*.cc all pass (camp_claims 264, join_words 17, kill_orders 62, meet 10, orders 58,
  settings 210 keys incl. SAFE_SOLO_PICKS and MEET_FIX, solo_pick ok, wage 14).
- `grok-job build` -> BUILD OK.
