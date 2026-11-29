# Code review findings, job OP

```json
[
  {
    "file": "bot_ai.cpp",
    "line": 16149,
    "summary": "Bots that are not pilots now act differently: a solo bot with `bot.stay` set never fishes, gathers, seeks prey or wanders again. The new `!bot.stay` guards at 16149, 16178 and 16183 apply to every bot, not only pilots, and `stay` is also set by a real player's 'stay' order (`bot_combat.cpp:3933`), which nothing clears when the bot leaves that party. Fix: gate these guards on the bot being a pilot (for example a `pilot.setStay` flag or `isPilot`), or clear `bot.stay` when the bot leaves a party.",
    "failure_scenario": "ORB_PILOT off. A player tells bot X 'stay', then the party disbands. `notePlayerFollow` only clears `stay` on joining a player party, so X keeps `stay=true` while solo. Before this change X wandered and found new camps; now it stands still indefinitely. This breaks the spec's 'with ORB_PILOT off, everything is exactly as before'.",
    "severity": "important"
  },
  {
    "file": "bot_ai.cpp",
    "line": 16388,
    "summary": "When the pilot accepts an invite, it calls `acceptInvite` directly and skips every step think's chain runs before accepting. Skipped: `stopActivity`, `stopCrafting`, the cast/synth `CanChangeState` wait, the bazaar close, `allianceTrustsClear`, the weapon gate, the 'party invite only while `PParty == nullptr`' check and the 'alliance only while `m_PAlliance == nullptr`' check. `pilotInviteBlock` re-creates only some of these. Fix: route `takeInvite` through the same preparation the chain does (stop crafting and activity, wait out a cast, clear trusts for an alliance), and refuse a party accept while already in a party or an alliance accept while already allied.",
    "failure_scenario": "A pilot is crafting or on a Solo activity and gets a party invite; the model calls `party_accept`. `acceptInvite` sends the accept, but `bot.crafting` and `bot.activity` stay set while it is now in a party. Alliance case: the bot leads a party with trusts and accepts an alliance without `allianceTrustsClear`, so the server rejects the join or it goes wrong.",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 1677,
    "summary": "While a pilot request is in flight and an invite is pending, think's whole invite chain is skipped. That chain also sends the bot's own queued outgoing invites (`bot.invites`, around `bot_ai.cpp:14578`) and handles `/prcmd` join requests. The spec says that while a request is in flight the bot keeps doing what `think` already does. Fix: return true only to block the accept/decline branches, and let the outgoing-invite and joinRequest branches still run.",
    "failure_scenario": "A pilot leading a party gets an invite, which triggers an event and a request. For up to LLM_TIMEOUT (30 s) every tick returns true from `pilotTakeInvite`, so its queued invites and a real player's join request go unanswered. With a slow gateway this repeats every time a new ask goes out.",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 1460,
    "summary": "A pilot accept decision is not tied to the person who sent the invite. `pilot.claim` records only accept/decline and party/alliance, and `pilotTakeInvite` checks only the invite kind. If think returns early before reaching `pilotTakeInvite`, a later invite from someone else gets accepted without being re-checked. Fix: store `InvitePending.entity.UniqueNo` with the claim, drop the claim when the inviter differs, and re-run `pilotInviteBlock` at answer time.",
    "failure_scenario": "The model accepts A's invite and the claim is set in `pilotThink`. The same tick, think returns early (shop trip, `onHourglass` and so on). A's invite expires, then pool bot B from another cohort invites. Next tick `pilotTakeInvite` sees a party invite plus `Claim::AcceptParty` and accepts B, bypassing the cohort, errand and JP rules.",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 1750,
    "summary": "Every fishing or crafting trip the pilot starts gets cut off after 10 minutes and labelled 'stuck'. The stuck check treats 'same spot, same activity' as stuck, and those trips normally stand still that long. `keep_going` does not refresh `heldAt`, so a 'fish' followed by keep_going answers hits the check. `pilotRelease` then stops the trip and blocks the pilot for another 10 minutes. Fix: treat an active fish, craft or gather trip (or engaged combat) as progress, or reset `heldAt` while the trip is still going.",
    "failure_scenario": "The model calls `fish`, then `keep_going` once a minute. At 10 minutes `stillHeld` is true (same zone, within 5 yalms, fishing unchanged). `stopFishing` runs, 'pilot Kagkor: stuck, think takes over' is logged, and pilot decisions stop for 10 minutes. This repeats on every pilot-started trip.",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 1624,
    "summary": "A real player's tell does not trigger an immediate decision when that player is on another map process. `noteLines` sets the event only if `zoneutils::GetCharByName(heard.from)` finds the sender, and that searches only zones on this process. Fix: decide 'real player' by name against the pool list (for example `!isPoolName`) instead of requiring a local entity.",
    "failure_scenario": "Split mode. A player in a zone served by another map sends Kagkor a tell. `GetCharByName` returns null, so no event fires and Kagkor waits up to ORB_PILOT_SECONDS. This fails test plan item (b).",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 515,
    "summary": "Pilot state is never cleared when a bot logs out. `pilots()` keeps `inFlight`, `holding`, `yieldUntil`, `claim` and `seen`, and the worker's results for an absent bot stay queued in `shared.results`. Fix: drop the bot's `Pilot` entry and its queued results on logout, or tag each result with the session it was asked in.",
    "failure_scenario": "Kagkor logs out mid-request, and the result (for example `travel(Jeuno)`) lands in `shared.results`. When Kagkor logs back in, `takeResult` applies that old travel at once. The stale `seen` and `lastParty` values can also fire a false 'party disbanded' event.",
    "severity": "important"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 803,
    "summary": "In split mode, `travel` refuses any zone served by another map process. `findZone` falls back to scanning `zoneutils::GetZone` for ids 1 to 299, and `placeFor` requires `GetZone(zone) != nullptr`; both see only local zones, so remote zones come back 'unknown zone' or 'no stand'. The normal camp walk handles remote camps (`pickPartyCamp` with `bestRemoteCamp`, and `travel()`). Fix: resolve names from a static zone table, and build a remote `Place` the way `bestRemoteCamp` does.",
    "failure_scenario": "Split server with Jeuno on map B and Kagkor on map A. The model calls `travel(\"Upper Jeuno\")`: the alias resolves, but `placeFor` returns nullopt, so the log shows 'refused (no stand)' every time. Unaliased remote zones log 'refused (unknown zone)'.",
    "severity": "nit"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 307,
    "summary": "A gateway reply containing any number in exponent form (for example `1e-05`) fails to parse, so the whole decision is lost. The number parser accepts only digits and '.', so `JsonReader::read` returns nullopt and the result is logged as 'no decision (HTTP 200)'. Fix: also accept 'e', 'E', '+' and '-' after the leading digits, as `strtod` already handles them.",
    "failure_scenario": "A gateway that reports timing or logprobs as `\"duration\":1.2e-3` gets every pilot request marked failed even though a valid tool call was returned.",
    "severity": "nit"
  },
  {
    "file": "bot_pilot.cpp",
    "line": 762,
    "summary": "The city alias table has a typo: 'windurstwails' should be 'windurstwalls'. 'sandoria' is also listed twice. The typo'd alias never matches, and 'windurstwalls' resolves only through the slower loop over 299 zones. Fix: correct the spelling and remove the duplicate.",
    "failure_scenario": "`travel(\"Windurst Walls\")` misses the alias table and depends on the zone-scan fallback. In split mode with Windurst Walls remote it is refused as 'unknown zone'.",
    "severity": "nit"
  }
]
```
