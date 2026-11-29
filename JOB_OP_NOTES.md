# JOB_OP notes

A named bot can ask the chat model what to do next. `ORB_PILOT` defaults to false. Only names in `ORB_PILOTS` are piloted. Everyone else is unchanged. The model picks one tool. The bot code that already walks, fights, parties, fishes, and crafts carries it out. No pool SQL was added. Kagkor's pool row is the manager's one-time test-server insert. The model name is not hardcoded: set `ORB_PILOT_MODEL` to `shitling` on the test server.

## What changed

Settings, `settings/bots.lua.example` 292–297, read with `settingOr` in `bots.h` 989–1018. `0` for seconds means 60. `0` for the hourly cap means 90.

| Key | Default |
| --- | --- |
| `ORB_PILOT` | `false` |
| `ORB_PILOTS` | `''` |
| `ORB_PILOT_SECONDS` | `60` |
| `ORB_PILOT_MODEL` | `''` (uses `LLM_MODEL`) |
| `ORB_PILOT_MAX_PER_HOUR` | `90` |

New file `bot_pilot.cpp`. CMake's glob of `modules/bots/*.cpp` picks it up. No `CMakeLists` change.

Hooks:

- `bot_ai.cpp:13457` `pilotThink` at the start of `think`.
- `bot_ai.cpp:13527` `pilotOnChat` when a line is stored.
- `bot_ai.cpp:14283` `pilotTakeInvite` is the first branch of the invite chain, so a pilot answer is not sent twice.
- `bot_ai.cpp` `pilotHoldsStay`: a piloted bot with `stay` does not start a fish/craft/gather roll, `seekPrey`, or `wander`. It still fights something already in view. Any other bot ignores that guard.
- `bot_ai.cpp:16337` `pilotInviteBlock` is the same decline set `think` uses before an accept (zoning, key-bot alliance, other cohort, JP-only, errand, solo beastmaster, alliance rules, zone-loop hold, stale party row).
- `bot_module.cpp:1023` `notePilotPool` after the pool loads.
- `bot_module.cpp:2181` `pilotOnLevel` on the level-up edge.
- `bot_trade.cpp:2850` and `3417` `startFishing` / `startCrafting` take `asked`. A pilot ask skips the chance roll and the cooldown. Rod, bait, bag space, and `busy()` still apply.
- `bot_trade.cpp:3747` `pilotCraftName` is the bot's main craft, for the state line and for `craft(skill)`.
- `bot_chat.cpp:3122` `linkshellSay` queues a canned linkshell line on the existing send path.

## When it asks

`pilotThink` (`bot_pilot.cpp:1704`) asks on a timer of `ORB_PILOT_SECONDS`, and sooner when an event latches: party id goes from nonzero to zero, a fishing/crafting/gather/activity goes idle, the bot dies, `InvitePending` changes, `pilotOnLevel`, or a tell from a character who is not a pool bot (`pilotOnChat`). The first observation does not latch. One request per bot at a time. The HTTP worker is the same shape as the party brain: the tick builds the body, the thread only posts.

While a request is in flight, `think` keeps going. A pending invite is held (`pilotTakeInvite`) so the invite chain does not accept or decline it before the model answers. Outgoing invites and `/prcmd` join requests still run. After the answer, an accept goes through `takeInvite` (stop the trip, wait out a cast, close a bazaar, clear trusts, weapon gate) and a decline uses `declineInvite`. The claim is tied to the inviter's id. Anything else lets the chain run.

## System prompt

`{}` is replaced with the bot's name before the request is sent, so the gateway sees the same opening chat uses (`You're Kagkor, ...`). `bot_pilot.cpp:61`.

```
You're {name}, choosing your own next action in Final Fantasy XI. Call exactly one tool.
The state message is what is true right now. reason is one short line, under 80 characters.
Real players come first: do not take their camp, their claim, their loot, or an alliance spot they need.
Do not leave a party that has a real player. Do not trade gil or items, and do not grant yourself anything.
travel uses the same walk you already use. If you cannot do a thing, call keep_going.
A tool you were refused is named at the end of the state. Pick something else.
```

The body is one chat-completions request: optional `model` (`ORB_PILOT_MODEL`, else `LLM_MODEL`), system plus the state as the user message, `tools` below, `tool_choice` `required`, `temperature` 0, `max_tokens` 200 + `LLM_THINK_TOKENS`. URL, key, and timeout are `LLM_URL`, `LLM_API_KEY`, and `LLM_TIMEOUT`.

## Tool schema

Exact `tools` array, `bot_pilot.cpp:70`. `reason` is required on every tool. An unknown name is ignored with one log line.

```json
[{"type":"function","function":{"name":"hunt_camp","description":"Pick the camp already used for a level and go there.","parameters":{"type":"object","properties":{"level":{"type":"integer"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"follow","description":"Follow this party or alliance member.","parameters":{"type":"object","properties":{"name":{"type":"string"},"reason":{"type":"string"}},"required":["name","reason"]}}},{"type":"function","function":{"name":"stay","description":"Stay put. Fight, but do not follow.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_invite","description":"Invite this person into the party.","parameters":{"type":"object","properties":{"name":{"type":"string"},"reason":{"type":"string"}},"required":["name","reason"]}}},{"type":"function","function":{"name":"party_accept","description":"Accept the pending party invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_decline","description":"Decline the pending party invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"party_leave","description":"Leave this bot-only party.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"alliance_accept","description":"Accept the pending alliance invite. ALLIANCE must be on.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"alliance_decline","description":"Decline the pending alliance invite.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"say","description":"Say this in /say.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"tell","description":"Send this as a tell.","parameters":{"type":"object","properties":{"name":{"type":"string"},"text":{"type":"string"},"reason":{"type":"string"}},"required":["name","text","reason"]}}},{"type":"function","function":{"name":"party_chat","description":"Say this in party chat.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"linkshell_chat","description":"Say this in linkshell chat.","parameters":{"type":"object","properties":{"text":{"type":"string"},"reason":{"type":"string"}},"required":["text","reason"]}}},{"type":"function","function":{"name":"fish","description":"Go fishing, the free-time trip.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"craft","description":"Go crafting, the free-time trip. skill is the craft name, or omit it.","parameters":{"type":"object","properties":{"skill":{"type":"string"},"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"gather","description":"Go gathering, the free-time trip.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"travel","description":"Travel to this zone or city by the existing walk.","parameters":{"type":"object","properties":{"where":{"type":"string"},"reason":{"type":"string"}},"required":["where","reason"]}}},{"type":"function","function":{"name":"rest","description":"Rest until healthy.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"log_out","description":"Log out the way a session already ends, once free.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}},{"type":"function","function":{"name":"keep_going","description":"Keep doing what you are already doing.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}}]
```

What each one does:

- `hunt_camp` calls `pickPartyCamp` and the existing head-out. Same zone and no party uses the solo activity walk. A real player's party, a bot who is not the leader, a dead bot, a citizen, a level outside `partySpread`, or a camp on hold is refused.
- `travel` resolves a city alias or a zone name, then the same head-out. No new path and no teleport.
- `follow` / `stay` / `rest` set the existing order flags.
- `party_invite` pushes the name onto the invite list `think` already sends, after the level-band and full-party checks. It does not kick anyone.
- `party_accept` / `alliance_accept` go through `pilotInviteBlock`, then the existing accept packet. `party_decline` / `alliance_decline` use `declineInvite`.
- `party_leave` calls `leaveParty` only when no real player is in the party.
- `say` / `tell` / `party_chat` / `linkshell_chat` use the canned send path, clipped to 110 characters.
- `fish` / `craft` / `gather` are the free-time trips. `craft` with a skill must be this bot's craft.
- `log_out` leaves a bot-only party, then sets `sessionEnds` to now, which is the existing paced logout.
- `keep_going` changes nothing.

A tool the bot cannot do logs `bots: pilot <name>: <tool> refused (<reason>)` and that reason is the next state's `Refused:` line. A tool name that is not in the schema logs `bots: pilot <name>: ignored <tool> (not allowed)`. A successful call logs `bots: pilot <name>: <tool>(<args>) — <reason>`, clipped to 160 characters.

There is no trade tool. Gil and items are never handed over.

## Sample state

Built only when a request is sent, from data the bot already holds. Capped at 1,000 characters. The zone line is the zone name only, so a gateway camp verdict still fits.

```
Kagkor Galka SAM/WAR 12 sub 6. HP 100 MP 40 TP 0. gil 500.
Zone: South Gustaberg. Doing: idle. Craft: cooking.
Party: none.
Invites: none.
Bag: willow fishing rod, little worm x12.
Chat: [Tell] Player: come fish.
Vanadiel 18:22.
Refused: fish (no rod).
```

`Last request failed.` is added on the line after a failed request. Rods, bait, crystals 4096–4103, and a prismatic hourglass are the bag line. Chat is the last six tells, party lines, or says that name the bot.

## Failures

A non-200, a timeout, or a body with no tool call logs `bots: pilot <name>: no decision (HTTP n)`, sets the failure flag, and does not change what the bot is doing. `think` keeps running. The next ask, including one triggered by an event, waits `ORB_PILOT_SECONDS`. The state then includes `Last request failed.`

The hourly cap logs `bots: pilot <name>: hourly cap` once until the window moves.

If ten minutes after a lasting decision (camp, travel, follow, stay, rest) the bot is still in the same zone, within 5 yalms, and on the same activity, the decision is dropped and `think` owns the bot for ten minutes. The log is `bots: pilot <name>: stuck, think takes over`. An active fish, craft, or gather trip, or a fight, counts as progress and is not cut off.

## Key off

`ORB_PILOT` false, or a name that is not in `ORB_PILOTS`: `isPilot` is false and every hook returns immediately. No request and no log. A bot that was piloted has the stay, follow, and rest that the pilot set cleared once, and the pilot session is dropped. Any other bot is unchanged. `notePilotPool` records pool names either way, and the missing-row warning only runs while the switch is on.

With the switch on, a listed name that has no pool row logs `bots: pilot <name>: no pool row` once at startup.

## M1RV test plan

Test server only. Leave `ORB_PILOT` false everywhere else. On the test server set `ORB_PILOT` true, `ORB_PILOTS` to `Kagkor`, and `ORB_PILOT_MODEL` to `shitling`. Kagkor needs the pool row the manager inserts. Do not grant items.

(a) Kagkor logs `bots: pilot Kagkor: <tool>(...) — ...` about once a minute and the matching action happens (a walk, a say, a follow, an idle `keep_going`).

(b) A real player sends Kagkor a tell. The next decision is within a few seconds, not a minute, and it is a reply (`say` / `tell`) or a `party_invite`.

(c) A tool the bot cannot do (fish with no rod, leave a party that has a real player) logs `bots: pilot Kagkor: <tool> refused (<reason>)`. The following decision is a different tool, and the state the model saw contains `Refused:`.

(d) Point `LLM_URL` at a closed port, or stop the gateway. Kagkor logs `no decision (HTTP ...)` and keeps hunting, following, or idling the way an unpiloted bot does. Requests do not fire every tick.

(e) Another bot's log has no `bots: pilot` line, and that bot's party, camp, and chat behaviour match a build with `ORB_PILOT` false.

`JOB_OP_TEST.json` watches (a), (c), and (d). (b) and (e) need a player and a second bot, so they stay in this plan.

## Self-review

Reviewed the uncommitted diff. Two findings, both fixed, then rebuilt.

| Severity | Location | Finding |
| --- | --- | --- |
| high | `bot_pilot.cpp:1454` | `party_accept` / `alliance_accept` called `acceptInvite` without the checks `think` uses. `pilotInviteBlock` (`bot_ai.cpp:16337`) now refuses zoning, a key-bot alliance, another cohort, a JP-only miss, an errand, a solo beastmaster, alliance rules, a zone-loop hold, and a stale party row. |
| medium | `bot_pilot.cpp` `stay` | `stay` set the flag, and a solo bot still ran `seekPrey` and `wander`. Those paths now return when a piloted bot has `stay` set (`pilotHoldsStay`). A party already honored `stay`. A bot that is not piloted is unchanged. |

Also fixed before the first clean build: a dead null dereference in the bag summary, the Windurst Walls alias (`windurstwails`), and `ZoneId::RuludeGardens`. An invite that arrives while a request is in flight is held so `think` does not answer it before the model does.

Build: `BUILD OK (lsb-bots-job-op)` after these fixes. No commit.

## Review fixes

Each finding in `REVIEW_FINDINGS.md` was real. All ten are fixed. `ORB_PILOT` off still returns from every hook before any of this runs.

| Severity | Where | Fix |
| --- | --- | --- |
| important | `bot_ai.cpp` `pilotHoldsStay` | The solo fish, seek, and wander guards use `pilotHoldsStay`, which is true only for a piloted bot with `stay` set. A player's stay order on any other bot no longer freezes it after the party ends. |
| important | `bot_ai.cpp` `takeInvite` | An accept stops crafting and the activity, waits out a cast, closes a bazaar, clears alliance trusts, and uses the weapon gate. A party accept while already in a party, or an alliance accept while already allied, is refused. `pilotInviteBlock` runs again at answer time. |
| important | `bot_ai.cpp` invite chain | `pilotTakeInvite` returning true skips only the accept and decline branches. Queued outgoing invites and `/prcmd` join requests still run while a request is in flight. |
| important | `bot_pilot.cpp` `claimFrom` | The claim stores the inviter's `UniqueNo`. A different inviter drops the claim. Zoning keeps the claim and waits. |
| important | `bot_pilot.cpp` `stillHeld` | An active fish, craft, or gather trip, or engaged combat, is progress. `pilotRelease` no longer cuts those trips off at ten minutes. |
| important | `bot_pilot.cpp` `noteLines` | A tell is from a real player when the name is not in the pool (`isPoolName`), including a player on another map. |
| important | `bot_pilot.cpp` `dropPilot` | Logout (`pilotOnLogout` from `finishLogout`) erases the pilot entry, drops queued jobs and results, and bumps an epoch so a result that lands after logout is not applied. |
| nit | `bot_pilot.cpp` `kZoneNames`, `placeFor` | Zone names come from a static table. A zone this process does not run uses `zoneReach`'s landing, the same stand `bestRemoteCamp` walks to. |
| nit | `bot_pilot.cpp` number parser | Exponent forms (`1.2e-3`, `1e+2`) parse. A bare `e` is left for the next token. |
| nit | `bot_pilot.cpp` `kCities` | `windurstwalls` is spelled correctly. The duplicate `sandoria` alias is gone. |

## Self-review

Bugbot and the project checklist, after the review fixes. Real ones fixed, then rebuilt.

| Severity | Location | Finding |
| --- | --- | --- |
| high | `bot_pilot.cpp` fish / craft | With `ACTIVITIES` on, `startFishing` / `startCrafting` never became the activity `runActivity` runs, so the trip did not start. `pilotArmFish` / `pilotArmCraft` now do what `startChosen` does. |
| medium | `bot_ai.cpp` `pilotGather` | `startGathering` only runs while `ACTIVITIES` is on. While it is off, a pilot ask uses `startGather` and skips the chance roll. |
| important | `bot_pilot.cpp` `pilotThink` | `isDead()` reads `PAI`. `pilotThink` returns before that when `PAI` is null. `pilotMoveBlock` does the same. |
| important | `bot_pilot.cpp` `realInParty` | Leave and logout now see a real player in any alliance party on this tick, not the `withPlayer` flag `think` sets later. |
| important | `bot_pilot.cpp` `notePilotPool` | Pool names are recorded even while the switch is off, so a reload that turns it on can still tell a bot from a player. |
| important | `bot_pilot.cpp` `pilotOnLogout` | Logout always drops the pilot session, including after the switch is turned off. A bot that stops being a pilot has the stay, follow, and rest that the pilot set cleared once. |

Considered and left: a `stay`, `follow`, or `rest` that does not move for ten minutes is still dropped. That is the spec's stuck rule. Fish, craft, gather, and a fight are the cases that count as progress.

Build: `BUILD OK (lsb-bots-job-op)` after these fixes. No commit.

## Follow-up: decision points

`FOLLOWUP_OP.md` asks that the model be asked only at material events, plus at most once per `ORB_PILOT_SECONDS` while idle, and that each decision be a bounded lease that `think` carries out without asking again. When this round started, `bot_pilot.cpp` already had most of that (written after the notes above, never described here). This section records what was checked, and what was changed. It replaces "When it asks", the system prompt, and the tool schema above: the live ones are `bot_pilot.cpp:64` (`kSystem`) and `bot_pilot.cpp:76` (`kTools`, now with `minutes` on every lasting tool and `until` on `hunt_camp`).

### Checked, already right

- **Leases.** `hunt_camp`, `travel`, `follow`, `stay`, `rest`, `fish`, `craft`, `gather`, and `keep_going` start a `Lease` (`bot_pilot.cpp:533`, `startLease` 1589) with a time limit (`minutes`, default 90) and stop conditions (`leaseEnded` 1611): hunt until level `until`, travel on arrival, rest when healthy, fish/craft/gather when the trip ends. `pilotStretch` (`bot_ai.cpp:16271`) stretches the hunt or travel walk and activity to the lease end, so `think` keeps running it. `keepHunt` (1679) re-aims through the existing camp picker every 30 s at most while a solo hunt lease has no activity. That is code, not a model call.
- **When it asks.** `pilotThink` (2655) queues a request only when an event is latched or `idleDue` (2784), and `idleDue` is false while a lease runs. Events: died, party or alliance changed, invite changed, bag full, the lease's goal or time limit, and a player talking. Level-up is no longer its own ask (`pilotOnLevel` is a no-op); the hunt lease's `until` covers it. One request in flight per bot, a failure waits `ORB_PILOT_SECONDS`, and `ORB_PILOT_MAX_PER_HOUR` still caps it.
- **State.** The user message leads with `Event: <why>.` and shows the roster only on a party/invite event and the bag only when idle or the bag is full (`buildState` 1717).
- **Minute line.** `bot_module.cpp:1271` appends `pilotMinuteNote()` to both forms of the `bots: tick ...` minute line: `, pilot N decisions/hour, M tokens/hour` over a sliding hour, for all pilots together (`pilotRateNote` 1978). Tokens come from the reply's `usage.total_tokens` (or prompt plus completion) at `bot_pilot.cpp:706`, and are counted for failed and yielded replies too. Decisions are replies that were applied (`noteDecision`, `takeResult` 2450). The suffix is empty while `ORB_PILOT` is off.

### Changed

| Where | Before | After |
| --- | --- | --- |
| `bot_pilot.cpp:1535` `releaseOrders`, 1554 `endLease`, 1589 `startLease` | A lease that ended (time limit, an event, `party_leave`, `log_out`) left the `stay`, `follow`, or `rest` order the pilot set. A stay lease that hit its 90 minutes kept `bot.stay`, so the next `hunt_camp` lease never seeked or wandered (`pilotHoldsStay`). | Ending a lease, or starting a lease of another kind, clears the orders this pilot set. A player's own stay order is never touched (only `pilot.setStay` / `setFollow` / `setRest`). |
| `bot_pilot.cpp:2686` event latch in `pilotThink` | Once a "player spoke" event was latched, a later stop (party changed, invite changed, bag full, lease goal or time limit) in the same wait was dropped, its baseline overwritten, and the lease kept running. | A stop still latches over a pending talk event. The event line is `<stop>; player spoke: ...`, and the lease ends. |
| `bot_pilot.cpp:2029` `keep_going` | During a lease (only reachable from a talk ask), `keep_going` replaced the lease with a fresh 90-minute `Keep` lease. | It leaves the running lease and its orders as they are and logs `keep_going(<lease> <label>)`. With no lease it starts a `Keep` lease as before. |
| `bot_pilot.cpp:1603` | `keep_going` started the ten-minute stuck hold, so an idle bot could be logged "stuck" and its own activity stopped. | A `Keep` lease does not start the hold. The stuck rule is for leases the pilot asked for. |
| `bot_pilot.cpp:519`, 846 | `minutes` 1 was allowed, which is the minute poll again. | `minutes` is clamped to 5..240. The prompt says so (`kSystem`). |
| `bot_pilot.cpp:1854` `buildState` | A talk ask during a lease did not say a lease was running. | `Lease: hunt_camp (until 20, 90 min), 45 min left.` is added while one runs, and the prompt says `keep_going` keeps it. `buildState` takes the tick. |
| `bot_pilot.cpp:2517` `noteLines` | Every party-chat line from a real player was an event, so a chatty party asked the model once per line while a lease ran. | A party line is an event only when it names the bot or the party has two members. Tells, and says that name the bot, are unchanged. Every line is still kept for the state. |
| `bot_pilot.cpp:677` `knownTool` | The array was sized 21 for 20 names, so an empty tool name matched the blank slot. | Sized 20. |

`REVIEW_FINDINGS.md`: all ten findings were re-checked in the code (`pilotHoldsStay` guards at `bot_ai.cpp:16125`, invite chain `pilotHolds` at `bot_ai.cpp:14288`, `takeInvite` `bot_ai.cpp:16519`, `claimFrom`, `stillHeld`, `isPoolName`, `dropPilot`, the static zone table, the exponent parser at `bot_pilot.cpp:322`, the `windurstwalls` alias). None is open.

Not verified: no live run. That the gateway returns `usage` (if not, the minute line shows `0 tokens/hour`), and how often a real player's tells drive asks in practice.

Self-review of this round: read the changed code twice. Checked the order of stay, follow, and rest flags against `startLease` for each lasting tool, `dropHold` followed by `endLease` on the stuck path, the stop-after-talk latch, and the starts_with matches in `buildState`. No further findings. Build: `BUILD OK (lsb-bots-job-op)` after these changes. No commit.
