# sync41.5 merge notes (branch sync41-5)

Base ddf70c4 (sync41-4, live on the test server)
+ grok/job-recruit2 @ 6311153 (RECRUIT_NEAR, zone-line freeze fixes)
+ grok/job-presence2 @ 69ddaca (ZONE_PRESENCE)

## Conflicts resolved

### bot_ai.cpp: idle-stand gate (ChkLate block)
Both exemptions kept, both comments kept:
- recruit: `!partyRouteOn(PChar, tick)` (a live party walk of a bot still in that party is not frozen by standIdle)
- presence: `bot.presenceZone == 0` (a ZONE_PRESENCE fill is not stood idle in its empty target zone)

### bot_route.cpp: footReach, one cache
- `FootRows { dist, hops }` (recruit) is the cached value.
- `FootKey { zone, minutes, dungeons, pastOpen }` with `std::tie` ordering (recruit's key) is the key.
- `footCache()` (presence's named accessor) returns `std::map<FootKey, FootRows>&`; footReach uses it.
- `footReach(from, dungeons=false, pastOpen=false) -> const FootRows&` (search body unchanged from recruit).
- `onFootWithinCap` reads `.dist` of the default key (unchanged from recruit).
- `recruitFootHops` reads `footReach(camp, true, pastZone(camp))` (unchanged).
- `footReachCached(from)` checks the default key `{zone, minutes, false, false}`: the key that
  onFootWithinCap / warmFootReachFrom / warmFootReach fill, so presence's cold-search budget counts
  exactly the searches onFootWithinCap would run. Recruit rows (dungeons=true) are separate entries and
  never satisfy it (they would be the wrong rows for a citizen-style plan anyway).
- `warmFootReachFrom(from)` warms the default key.
- Presence code in bot_ai.cpp only uses onFootWithinCap / footReachCached / warmFootReachFrom
  (footReach is file-local to bot_route.cpp), so no caller there changed. bot_citizen.cpp uses
  onFootWithinCap only.
- Merge hazard checked: the recruitFootHops / footReachCached hunk shared one closing brace; each
  function has its own now (compile confirms).

### tests/settings_test.cc
Required-key list now also names ZONE_PRESENCE and ZONE_PRESENCE_FLOORS (both in settings/bots.lua.example).

## Behaviour
Every existing caller sees the same rows as before: default-key callers get the same search as
ddf70c4 / presence2, recruit callers get the same rows as recruit2. The only change is that both
features' entries now live in one map (memory: one FootRows per distinct key, as in recruit2).

## Verification
- `grok-job build`: BUILD OK (37 bot objects compiled).
- tests/*.cc: all 11 pass (camp_claims 264, join_words 17, kill_orders 62, meet 12, orders 58,
  party_gather 12, presence 138, recruit 97, settings 214 keys, solo_pick, wage 14).

## Interaction to watch on the test server (both switches on)
- A presence-sent bot that is picked up by RECRUIT_NEAR (presence arrival seeds `beginRecruit`): both
  exemptions in the idle-stand gate apply independently, no ordering dependency.
- Presence's per-check cold budget (2 searches) does not count recruit-key searches; RECRUIT_NEAR
  bands may still run their own uncached searches on the same tick (as in recruit2).
