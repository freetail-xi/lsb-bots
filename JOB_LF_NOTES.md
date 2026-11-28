# Job LF notes

Bot logout (`bot_module.cpp` `logout`) follows the timed-out client in `map_session_container.cpp` (save, despawn a charmed jug, `status = Shutdown`, `charutils::removeCharFromZone`, then `PChar.reset()`). `removeCharFromZone` (`charutils.cpp:7586`) and `~CCharEntity` (`char_entity.cpp:268`) are what actually drop the server's pointers. The free is `PChar.reset()`, which now waits until the zone pass has erased the pointer.

One hold is not dropped by that path. `CZoneEntities::charTick` (`zone_entities.cpp:1954`) inserts the raw `CCharEntity*` into `m_charsToChangeZone` when `requestedZoneChange`, `requestedWarp`, or `status == Shutdown`. The zone pass writes through that pointer (`zone_entities.cpp:2141`) and only then erases it (`zone_entities.cpp:2196`). A real player's character stays alive until the client times out, which is after that erase. Bot logout freed it in the same call. The zone pass yields before the loop (`zone_entities.cpp:2132`), so a logout running in that window freed the character and the resumed pass wrote the freed object. The next `malloc` (the fight in `combatSpot`) is where glibc reported it. Session and rotate logout do not look at `requestedZoneChange`, so a bot walking a zone line can be logged out while it is in that set.

## What changed

If the character is still in a zone, logout does not free it in that call. Flags are not membership of `m_charsToChangeZone`: `HomePoint` can clear `requestedWarp` and leave the pointer in the set. Logout sets `status = Shutdown` and `requestedZoneChange`, the same shape as `SendDisconnect` (`charutils.cpp:6922`). The zone pass then takes its shutdown branch (`zone_entities.cpp:2160`): `ForceLogout`, `removeCharFromZone`, erase from the set. `CharZoneOut` nulls `loc.zone` (`zone.cpp:1359`) in that same pass, before the pass yields. The next bot tick sees a null zone and frees. Until then the bot is skipped by think, so `enterZone` cannot load a second character.

A logout whose character is not in a zone still frees inside `logout`, as before.

The pet is despawned the way `DecreaseZoneCounter` does it, then `PPet` is cleared, because the pet tick runs before the zone pass and deletes a pet marked `Disappear`. Trusts already drop `PMaster` in `CTrustController::Despawn` (`trust_controller.cpp:81`).

## References

Likelihood is for this crash (heap metadata already wrong, noticed on the next `malloc` about 40 ms after the logout line).

### Pending zone change — high

Server: `zone_entities.cpp:1954` inserts, `zone_entities.cpp:2141` writes, `zone_entities.cpp:2196` erases. The set is private. Nothing in `removeCharFromZone` or the destructor erases it.

Bot: an in-zone logout marks Shutdown and frees only after `loc.zone` is null. That null is written in the same pass that erases the pointer, before the pass yields.

This is the one that matches the crash. A write through the freed character in the resumed zone pass corrupts the heap; the next growing allocation in `combatSpot` is where it shows up.

### Mob enmity and battle target — low

Server: `zone_entities.cpp:612` `LogoutReset` (nulls `PEnmityOwner`, `enmity_container.cpp:94`), `zone_entities.cpp:620` clears `battleTarget` when it compares equal. `battleTarget` is an `EntityId` (`entity_id.h:36`); `resolve` looks the entity up and returns null once it is off the zone list (`entity_id.cpp:74`).

Bot: the zone pass calls `removeCharFromZone` for an in-zone logout. Already the server's call. Not a raw pointer left behind for a mob in `m_mobList`.

### Allies — medium, now cleared

Server: `DecreaseZoneCounter` walks `m_mobList` only. Allies are a separate list. `LogoutReset` is not called for them. An ally tick that still had `PEnmityOwner` set would write the freed character.

Bot: `clearOutsideRefs` while the character is still in the zone, and again just before the free, using the zone pointer saved at logout. Same `LogoutReset` and `setBattleTarget(nullopt)` the mob loop uses. Instance allies go through `ForEachAllyInstance` while `PInstance` is set, and through `ForEachAlly` on the saved zone once it is not.

Less likely than the zone set (allies are rare next to a bot logout) but it is a real raw pointer the server left.

### Pet master — low

Server: `zone_entities.cpp:546` despawns or hides the pet, `zone_entities.cpp:571` and `zone_entities.cpp:590` set `PPet->PMaster = nullptr`, then `PPet = nullptr`. Charmed jug pets (`TYPE_MOB`) are `petutils::DespawnPet` in `map_session_container.cpp:258`, which nulls `PMaster` (`petutils.cpp:1454`).

Bot: `DespawnPet` for a jug, same as the session cleanup. `quietFollowers` then mirrors the rest of `DecreaseZoneCounter`'s pet block (despawn packets, perpetuation, `setPetZoningInfo`) and clears `PPet` so the pet tick can delete a `Disappear` pet without the later zone pass using it.

### Trusts — low

Server: `charutils.cpp:7622` `ClearTrusts` before the zone counter, and `zone_entities.cpp:595` again. `CTrustController::Despawn` sets `PMaster = nullptr` before the despawn state (`trust_controller.cpp:81`). `trustTick` returns immediately when `PMaster` is null (`trust_controller.cpp:96`).

Bot: `quietFollowers` calls `ClearTrusts` before the wait, and the zone pass's `removeCharFromZone` calls it again. A trust tick during the wait sees `PMaster` already null.

### Party and alliance — low

Server: on `status == Shutdown`, `charutils.cpp:7633` `RemoveMember`, or `dissolveAlliance` / `removeParty` when the leader is alone in an alliance. `RemoveMember` (`party.cpp:265`) erases the member and clears `PParty`. `~CCharEntity` (`char_entity.cpp:343`) `PopMember` if `PParty` is still set. `dissolveAlliance()` defaults to `playerInitiated = true` (`alliance.h:48`) and does not touch the member list; `PopMember` in the destructor still runs before the memory is released.

Bot: the immediate path calls `removeCharFromZone` with `Shutdown` before `finishLogout` (`bot_module.cpp:3350`). The delayed path lets the zone pass do that call, and `finishLogout` (`bot_module.cpp:3206`) runs only after that pass. The destructor backstop is unchanged.

`m_PLeader` / `m_PSyncTarget` / `m_PQuarterMaster` are cleared in `RemoveMember` / `PopMember`. Other bots do not keep a `CCharEntity*` leader across ticks; `gLeadRows` (`bot_ai.cpp:10068`) stores an id.

### Linkshell and unity — low

Server: `~CCharEntity` `char_entity.cpp:282` and `char_entity.cpp:292`, `CLinkshell::DelMember` `linkshell.cpp:141`. That runs inside `PChar.reset()`, before the allocator gets the block back. The server's own logout does not clear these any earlier.

Bot: same destructor, `bot_module.cpp:3247`. No gap.

### Zone character list and other players' spawn lists — low

Server: `zone_entities.cpp:644` erases `m_charList`. `CZone::DecreaseZoneCounter` (`zone.cpp:867`) then `DespawnPC` (`zone_entities.cpp:802`), which erases this id from every remaining character's `SpawnPCList`. An instance uses `CZoneInstance::DecreaseZoneCounter` (`zone_instance.cpp:171`), which does the same on the instance's entity list.

Bot: through `removeCharFromZone`, immediate or on the zone pass. The character is off both lists before the free.

### Claim, battlefield, trade, wide scan, synth, fishing — low

Server, all inside the logout path before the destructor: `zone_entities.cpp:540` `RelinquishClaim`, `zone_entities.cpp:607` battlefield leave, `charutils.cpp:7594` trade abort, `charutils.cpp:7614` wide scan cleared, `zone_entities.cpp:627` synth, `zone_entities.cpp:638` fishing. Mog house close is `zone_entities.cpp:543`. Treasure pool `delMember` is `zone.cpp:1346` and again in the destructor (`char_entity.cpp:274`); `delMember` nulls `PTreasurePool` (`treasure_pool.cpp:131`).

Bot: `declineTrade` / `bazaarShut` at `bot_module.cpp:3320` before `removeCharFromZone`, which does the rest. Packets are cleared in the destructor (`char_entity.cpp:272`).

### Lua, timers, gEventBot, gOnline, routeBot — not this crash

`CharZoneOut` calls `luautils::OnZoneOut` (`zone.cpp:1319`) while the character is alive. There is no Lua registry of `CCharEntity*` that logout walks. Event `targetEntity` on other characters is cleared for a deleted mob or NPC (`zone_entities.cpp:2060`) and was not cleared for a logging-out player. `bot_module.cpp:545` now nulls those when they point at the bot. Unlikely: events target NPCs.

`gEventBot` (`bot_ai.cpp:416`) is a `Bot*`, cleared when `think` returns (`bot_ai.cpp:421`), before `drainLogouts`. `gOnline` (`bot_ai.cpp:7072`) is cleared at `bot_ai.cpp:7114`, also before logout. `routeBot` (`bot_route.cpp:3115`) is written and never read. None of these is a `CCharEntity*` that logout has to drop.

Mob action-queue timers capture the mob, not the player (`mob_controller.cpp:1994`).

### Handoff — do not free while the zone pass may still hold the character

`takeHandoffs` calls `handoff`, and `handoff` frees the character in that call (`removeCharFromZone`, then `PChar.reset()`). That free has the same shape as the soak crash when it runs while the zone pass has the pointer in `m_charsToChangeZone`. A handoff does not mark Shutdown and does not rewrite party rows. If the bot has a zone change or a warp requested, status Disappear or Shutdown, a pending zone change, a deferred logout, changed zone within the last two ticks, or had `requestedWarp` set within the last two ticks, the row is requeued for a few seconds. When none of those are set, `handoff` runs as it did before this job. See Review fixes (round 3) and Review fixes (round 4).

## Review fixes

1. Fixed: an in-zone logout always marks Shutdown and frees only after `loc.zone` is null, which is after the zone pass has erased the pending-zone pointer. HomePoint-at-cap no longer frees a pointer the set still holds.
2. Fixed: if that pass already chose a zone change (`shuttingDown != 1`), the free does the logout party removal, sets `char_stats.zoning` back to 0, and writes the position saved before the wait.
3. Fixed: `quietFollowers` mirrors `DecreaseZoneCounter`'s pet block (ability table, despawn packets, avatar perpetuation, `setPetZoningInfo`) before it nulls `PPet`.
4. Fixed: `releaseFinishedLogouts` runs before the tick's first `erase_if`, so a bot freed there is out of `online_` before census and parties.
5. Fixed: the zone pointer is kept on the deferred logout, and `clearOutsideRefs` runs again with that zone just before the free.
6. Superseded by round 3: an in-zone handoff used to mark Shutdown and write the party rows back. That path is gone.
7. Fixed: `keepRecruit` is computed before Shutdown clears `PParty`, and that result is what `finishLogout` applies.
8. Fixed: the empty-server loop, the over-cap pick, and `enqueueLogout` skip bots already in `releaseAfterZone_`.
9. Fixed: the logout comment says Shutdown is what makes the pass erase the pointer, and that Disappear is not set membership.
10. Fixed: `clearOutsideRefs` and `quietFollowers` are in the anonymous namespace.

## Review fixes (round 3)

This replaces the handoff in item 6 above. Logout deferral is unchanged.

1. Fixed: a handoff no longer marks Shutdown or writes party rows back. `takeHandoffs` requeues the row for a few seconds while a zone change, a warp, Disappear, Shutdown, a pending zone, a deferred logout, or a zone change in the last two ticks means the zone pass may still hold the character. When it is quiet, `handoff` removes the character and frees it as it did before this job.
2. Gone with that: there is no waiting handoff that saved the destination coordinates into the source zone, so a logout cannot leave that pair behind.
3. Gone with that: there is no held handoff whose destination can change while the port stays on the old map.
4. Fixed: the party snapshot and its write-back are gone, so a handoff no longer puts members back who left during a wait.
5. Fixed: a bot waiting on a deferred logout is skipped by formParties, egMaintain's form, recruit, and refill, keyAllianceTick, the harem invite and hunt-leader check, sendDueInvites, askSeekers, the lotter pick behind setLootBots, retryCohortPearl, handleChat, chatter, and deliverChat. The endgame roster count still sees them, so that short wait does not disband the run.

## Review fixes (round 4)

1. Fixed: `noteZones` records the tick `requestedWarp` was last set, and `zonePassHolds` keeps holding for two logic ticks after that flag clears, the same window as a zone change. A handoff no longer frees a character HomePoint left in `m_charsToChangeZone`.
2. Fixed: `travel` checks `zonePassHolds` before it writes `loc.p` and `loc.destination` for a cross-map destination. While the zone pass may still hold the character, the old position stays and the trip is tried again later.
3. Fixed: `OnIncomingPacket` returns before `leaveParty` or `leaveAlliance` when the bot is waiting on a deferred logout.
4. Fixed: `rotate` skips bots that are already leaving, and names a bot only when `enqueueLogout` accepts it.
5. Fixed: the logged-out online count skips bots that are still waiting on a deferred logout.
