# Job ES notes

Weekly event nights for Keystone, Yamato, Famiglia, and the Harem hunt crew. `EVENT_SCHEDULE` defaults to false. With it off, every gate below is a no-op and the duties start exactly as they do today.

The clock is the map host's local time, worked out once a minute per group in `eventScheduleTick` (`bot_module.cpp:1567`, immediately before `keyAllianceTick`). A settings reload is seen on the next pass (`settings::detail::generation`).

## Start paths

| Start | Where | Gate when `EVENT_SCHEDULE` is on |
|---|---|---|
| Alliance forming | `cohortPass` `bot_keyalliance.cpp:623`, `entryHolder` `:121`, `formAlliance` `:446` | Outside a sky, sea, or dynamis slot, `closeOutside` (`:577`, called at `:641`) dissolves a bot-only alliance that is not in the zone and has no real player. During the meet and the run, the holder must carry that night's item and `eventAttends` (`:144`, `:512`). The idle break (`:412`) does not dissolve while the slot is open, so a 30-minute meet is not thrown out at the start. |
| Trail Markings | `approachDynamis` `bot_ai.cpp:8450`, the think branch `:15981` | A bot-led run opens the markings only while `eventRunning(cohort, "dynamis")` and that bot attends (`:8505`, `:15984`). A real player already inside is not blocked. During the meet they walk to the home city instead. |
| Sky and Sea entry | `refuseEvent` `bot_ai.cpp:8112` (schedule check `:8188`), `keyEventEntrance` `bot_keyalliance.cpp:692` | Bot-only zoning into Sky, Sea, or Dynamis is refused unless that duty is in its run and the bot attends. Following a real player stays open any night. On a sky or sea run, the alliance leader who holds the item travels to Hall of the Gods or the Al'Taieu home point (`think` `:15989`). This travel is not called when the switch is off, which is today's behavior: those alliances do not walk in by themselves. |
| Harem NM hunt | `haremSteer` `bot_harem.cpp:1484` | A new hunt starts only on an NM run, for members who attend (`:1532`). Off that window the current hunt is released (`:1535`) unless it is an `HNM_CAMP` king camp. Alliance invites skip members who sat the night out (`:1730`). |
| Hourglass errand | `onHourglass` `bot_hourglass.cpp:758` | A trip already walking (`bot.hourglass`) is left alone. A new `begin` waits until that cohort's Dynamis meet or run, and until that bot attends (`:842`). |
| `EG_FARM` | `formOne` `bot_eg.cpp:693` | `eventFarmOpen` (`:695`) is true whenever the switch is off. On, a new party forms only during the built-in farm slot (see below). A party already out finishes on `EG_FARM_MINUTES`. |

The meet itself is in `think` (`bot_ai.cpp:15927`): a leader with no real player in the alliance, who attends and is not already on an errand, travels to that cohort's home city. Members follow.

## Default week

Evenings at 20:00, about three nights, weekends earlier, and the shells on different nights. That is the shape of a 75-era endgame linkshell (Sky on a couple of weeknights, Dynamis on a weekend day), not one canonical calendar. Dynamis is 60 minutes plus extensions on BG-Wiki, and reentry was historically about 72 hours: https://www.bg-wiki.com/ffxi/Dynamis

| Group | Setting | Default |
|---|---|---|
| Keystone | `KEY_SCHEDULE` | `sat 14:00 dynamis; tue 20:00 sky; thu 20:00 sky` |
| Yamato | `JP_SCHEDULE` | `sun 08:00 dynamis; wed 08:00 sea; fri 08:00 sky` |
| Famiglia | `WINDY_SCHEDULE` | `mon 20:00 sky; wed 20:00 dynamis; sat 19:00 sea` |
| Harem | `HAREM_SCHEDULE` | `wed 14:00 nm; fri 20:00 nm; sun 19:00 nm` |
| EG farm | none | `tue 20:00 farm; thu 20:00 farm; sat 20:00 farm` |

Yamato's 08:00 is 22:00 in Japan when the host is US Eastern. `JP_SCHEDULE` moves it. Famiglia's Saturday sea is 19:00 so it does not sit on Keystone's afternoon Dynamis. Harem's three nights sit in the gaps. The farm is the pool party, not a cohort, so it has no setting string.

Sky and Sea run 120 minutes, Dynamis 120 (the hour plus one extension), hunts and the farm 180. The meet is `EVENT_GATHER_MINUTES` (30) before the start, clipped at midnight. A run that passes midnight is yesterday's slot, not a second start the next morning.

A bad string is logged once (`bots: <group> schedule '...' is not valid; using the default`) and that group's built-in week is used. An empty string is the default, with no warning.

About `EVENT_SKIP_CHANCE` percent of nights (default 10) are skipped or moved one day, from a hash of the date and the slot, so a restart does not re-roll. Half of those move one day, half are skipped ("not enough people"). A Dynamis move that would still fall inside 72 hours becomes a skip. The moved night does not roll again. About 15% of members sit a night out, again from a stable hash. The 72-hour lock is the unix time of the last Dynamis this process actually started. It is memory only: a restart forgets it, and the skip or move line can log once more.

## HNM camp

`HNM_CAMP` defaults to false. On, outside an NM window, one Harem party may camp Fafnir, Adamantoise, or Behemoth when that window is open. The window is the server's own, read by `kingDue` (`bot_harem.cpp:440`): `75600 + math.randomInt(0, 6) * 1800` is 21 to 24 hours (`era_hnm_system.lua:125` Fafnir, `:258` Adamantoise, `:391` Behemoth). The server vars are `[HNM]Fafnir`, `[HNM]Adamantoise`, and `[HNM]Behemoth`, and the HQ form (Nidhogg, Aspidochelone, King Behemoth) comes from the kill streak, not a guess. Era off means kings are not hunted.

A real player within 40 yalms of the pop, or who has claim, is left alone. Someone already in the crew's party or alliance does not count. The camp does not form the two-party alliance. The log is `bots: harem <name> camps <nm> (window open)` and, if a player walks up, `bots: harem <name> leaves <nm> (a player is camping)`.

## Sky and Sea spots

Hall of the Gods arrival is the zone script's repaired position, `(-0.011, -1.848, -176.133, rotation 192)` (`scripts/zones/Hall_of_the_Gods/Zone.lua:18`). Al'Taieu is home point 1, `!pos 7 0 709 33` (`scripts/zones/AlTaieu/npcs/HomePoint#1.lua:4`). The leader uses the existing `travel()`. Dynamis still uses the Trail Markings.

## What a player hears

A player in that linkshell (the pearl), or who tells a bot or names one, and asks about the next event, gets one canned line: `Dynamis Saturday 2pm, meet in Bastok`. Times are 12-hour, and `:00` drops the minutes. If nothing is ahead: `Nothing on the schedule.` Yamato may say that English line. A shout that names nobody is not answered, so the cohort is not picked at random.

## Settings

Documented in `settings/bots.lua.example` and `BOTS_GUIDE.md`.

- `EVENT_SCHEDULE` (false)
- `EVENT_SKIP_CHANCE` (10)
- `EVENT_GATHER_MINUTES` (30)
- `HNM_CAMP` (false)
- `KEY_SCHEDULE`, `JP_SCHEDULE`, `WINDY_SCHEDULE`, `HAREM_SCHEDULE`

Logs: `bots: <group> event <kind> starts|ends`, `skipped (not enough people)`, `moved to <Weekday> <8pm>`, `dynamis waits (72 hours)`, and once a minute `bots: <group> gathering for <kind> in <City> (starts <time>)`. The farm meet is `bots: eg gathering for the farm (starts ...)`.

## Test plan

1. Leave `EVENT_SCHEDULE` false. Sky, Sea, Dynamis, the hourglass, Harem hunts, and `EG_FARM` start under the same switches as today. No schedule log lines.
2. Set `EVENT_SCHEDULE` true and set one group's string so a slot starts about five minutes ahead (`EVENT_GATHER_MINUTES` 5 is enough to see the meet). That group gathers in its home city, the alliance forms, and on the hour the leader enters (markings for Dynamis, Hall of the Gods or Al'Taieu for Sky and Sea).
3. Outside a slot, the same group does not form that alliance, does not open the markings, and does not walk into Sky or Sea on its own. A real player already leading them in is still followed.
4. Ask in the linkshell, or tell a bot, "when is the next dynamis". The reply names the day, the time, and the city.
5. Set `HNM_CAMP` true with the era HNM window open and stand on the pop. The crew does not take it. Step off and they may camp with one party.
6. A bad `KEY_SCHEDULE` logs once and Keystone keeps the built-in week.

## Self-review

- `withinLock(0)` would have treated a failed `mktime` as locked forever after the first Dynamis. A zero stamp is not a lock.
- A moved night was recorded only when the line was logged, so "when is the next event" could miss the moved day. The extra day is recorded whenever the call is Move. The decided-row pointer is copied out before that insert, so a reallocation cannot dangle it.
- `phaseAt` treated a slot that crosses midnight as already running in the early morning of the same day (Friday 23:00 Sky looked open on Friday at 00:30). The spill is only yesterday's slot.
- With `HNM_CAMP` on, a field hunt picked during the NM night was kept after the slot, because "kings allowed" skipped the release. A hunt is released off the night unless it is a king camp.
- `playerNearSpot` counted a real player the crew had invited. Party and alliance members are not "a player camping".
- A shout heard by several cohorts, with no pearl and no name, took the first listener after a shuffle and could announce the wrong shell. The reply now requires the pearl, a tell, or the named bot.
- Bugbot reported that same chat bug. Its validator dropped the finding; the fallback is gone anyway.
- The gather line once a minute is what this job asked for. It is not a per-tick log.
- The 72-hour lock and the "already logged" bit are memory only.
- Bot-led Sky and Sea travel exists only while the schedule is on. Switch off, they still do not walk in by themselves.

## Review fixes (2026-11-29, Claude, after REVIEW_FINDINGS.md)

- **Sky/Sea alliances never broke up.** `closeOutside` (bot_keyalliance.cpp) now only spares an alliance that is past the entrance (`AllianceView::inside`: Ru'Aun, the Shrine, Hu'Xzoi, Ru'Hmet or Dynamis), and that only for one hour after the slot. One at Hall of the Gods or Al'Taieu, or in town, breaks up when the slot ends. A real player still keeps it.
- **Hourglass errands only ran in the Dynamis window.** They now run off-night: `onHourglass` returns during `eventBusy(cohort)` (the meet or run of any kind) and is free otherwise.
- **Attendance per member.** `eventSitsOut(bot)` (bot_schedule.cpp). During the meet or run, a member sitting out is not seeded or invited by `formParties`, and one already in a bot-only cohort party (no alliance, not in an event zone) leaves it (`bots: <name> sits tonight's <kind> out`). A leader sitting out leaves too, so the party is not kept home. The per-bot refusals in `refuseEvent` and `approachDynamis` now agree with the party.
- **Midnight re-roll.** `Live` carries the occurrence's own year/yday; `eventAttends` hashes those, not `gToday`.
- **72-hour lock bypass.** `consider()` checks `withinLock` again when a Dynamis night comes round, moved-in nights included, and flips the cached call to Hours. `withinLock` ignores the run that set `gLastDynamis` itself (`last < when`).
- **Schedule questions swallowed requests.** `eventAsk` answers only a clear question (a `?`, or a line starting "when"/"what time"), and never a line with join, invite, follow, come, reserve, notify or a king's name. Those go on to their own handlers.
- **Leaders bounced between the meet and camp.** During the meet, a party leader already in the home zone returns from think (holds) instead of falling through to the head-out branches.
- **New Year prune.** `dayNumber(year, yday)` is days since 1970.
- **Wrong kind for a group.** `loadBook` rejects a slot whose kind the group can't run (`kindFits`): sky/sea/dynamis for Keystone, Yamato, Famiglia; nm for the Harem. It logs once and uses the default.

## Pop notices and reservations (2026-11-29, Claude)

New file `bot_hnm.cpp`, all behind `HNM_CAMP`.

- **Kings.** The kind-2 rows of `harem::kNms`, grouped by server var: Fafnir/Nidhogg, Adamantoise/Aspidochelone, Behemoth/King Behemoth. A row's `mob` is the NQ name.
- **Table.** `bot_hnm_requests (charid, kind 0 notice / 1 reserve, mob, item, queued_at, misses)`, primary key `(charid, kind, mob)`, which is also "one reservation per player per king". Created with `CREATE TABLE IF NOT EXISTS` and read on the first `hnmTick`. Each change is a `REPLACE` or `DELETE` of one row. No per-tick SQL.
- **Tick (every 15 s).** Per king: window open (`GetServerVar(var)` is past, not up) → one tell per window to each online subscriber. Up edge → pop tell. While up, reservers in the zone and grouped with a Harem bot are marked present. Down edge → everyone else in that king's lines gets a miss; 3 misses drops the row. 14 days drops it too.
- **Drop list.** `m_DropID` of the king's mob in its zone → `itemutils::GetDropList`, both plain items and groups. The player's line is matched against the item names (longest match).
- **Chat** (`hnmChat`, from `handleChat` before the JP and join handlers). A tell to a Harem bot, or a party or linkshell line a Harem bot hears. Intents: stop notices, cancel reservation, place in line, reserve, notify, "when is <king> up". A non-king NM gets "We're not camping that one." Anything else falls through.
- **Loot.** `passLoot` asks `hnmReservedPass` first: a reserved item is passed by every bot. The first one in line who is in the pool gets the reservation fulfilled (row removed; the item stays "held" for 5 minutes so every bot keeps passing). `bot_eg.cpp` never sell-lots a reserved item. A bot-only pool (no real player) never lots anything anyway; the server's random award can still give it to a bot, and the player keeps their place.

### Test (JOB_ES_TEST.json)

1. `HNM_CAMP` true. As a player, tell a Harem bot "tell me when Fafnir's up". The reply confirms. `bots: hnm notices for <you>: Fafnir`.
2. Tell it "reserve Ridill". "You're #1 in line for Ridill from Fafnir..." and `bots: hnm reserve Ridill for <id> (place 1)`.
3. Set `[HNM]Fafnir` to a past time (GM `!setservervar`) and wait 15 s: the window tell. Spawn Fafnir (`!spawnmob`): the pop tell.
4. Join the crew's party, kill it with Ridill in the pool (or `!additem` is not the same — use a drop-rate override). Every bot passes Ridill; `bots: hnm reservation Ridill goes to <id>`.
5. "where am I in line?" → nothing reserved. "when is Behemoth up?" → a window line. "tell me when Leaping Lizzy pops" → "We're not camping that one."

### Self-review

- An empty item name would have matched every line through `saysPhrase("")`; names are checked non-empty first (cancel and reserve).
- Window tells use the server var's pop time as the window id, so a restart may send one repeat tell for a window that is already open. Acceptable.
- Presence only counts a reserver in the king's zone and grouped with a Harem bot while the king was up.
- Tells come from any online Harem bot. With none online, nothing is sent (the player is not told otherwise).

## Review round 2 (2026-11-29, code review of the Claude round)

- **Reservations applied to every pool.** `hnmReservedPass` now counts only a pool in that king's zone with a Harem bot in it, and only that king's lines. The 5-minute hold is per (zone, item). `bot_eg.cpp` no longer checks reservations at all (EG farm pools are not crew kills); `hnmReserved` is gone.
- **"cancel my Ridill reservation" cancelled all of them.** An item named cancels only that item; else a king named cancels that king's; else all.
- **The crew left a king it was fighting.** `crewEngaged(leader)` (leader, party or alliance engaged). The player-camping release only runs before the crew is fighting; the end of the hunt night keeps a hunt that is going and engaged.
- **HNM_CAMP without EVENT_SCHEDULE.** `campRules` sets `hunt.camp` for a king whenever HNM_CAMP is on outside the hunt-night window, so one party, no alliance, and leaving a player's camp apply without the schedule too.
- **The post-slot hour could not move inside.** `refuseEvent` no longer refuses a move from one zone of the same event to another (Ru'Aun to the Shrine, Hu'Xzoi to Ru'Hmet, within Dynamis).
- **Sit-outs stuck in the alliance.** A sit-out leaves its bot party even when that party is already in a bot-only alliance, as long as it is outside the event zone.
- **72-hour lock lost on restart.** Stored in server var `[BOTS]LastDynamis<cohort>` when a Dynamis starts, read on the first refresh.
- **Gather line every minute.** Printed once, on the edge into the meet.
- **A meet just after midnight was cut short.** `considerTomorrow` opens the meet the evening before (00:15 with a 30-minute meet starts at 23:45).
