# Job ES: event groups keep a weekly schedule, like real linkshells (2026-11-28)

The owner: **"The event bots should only do events a few days out of the week, with some exceptions later on for the hunt crew as Kings will be random. We'll figure out an official schedule later but for now tailor it to how real life guilds run event groups."**

Today the endgame groups (Keystone, Yamato, Famiglia, the Harem NM hunts) run Sky, Sea, Dynamis and NM hunts whenever their switches and levels allow (`ENDGAME_WAKE`, `SKY`, `SEA`, `DYNAMIS`, `KEY_ALLIANCE`, `HAREM_NM`, `DYNA_HOURGLASS`). Find every place an event is started: alliance forming, Trail Markings entry, Sky/Sea entry, the Harem NM hunt, hourglass errands and `EG_FARM` parties.

## The schedule
New switch `EVENT_SCHEDULE` (default **false** = today's behaviour). When true, each group runs events only in its slots. Server local time (the map host's clock), real days.

Defaults modelled on how era endgame linkshells ran (cite bg-wiki/FFXIclopedia or old LS pages where you can; the shape matters more than the exact days):
- Events are evenings: start about 20:00, about 2–3 hours (Dynamis is its 1 hour + extensions; Sky and Sea about 2 hours plus setup). Members gather in the home city about 30 minutes before, alliance forms, then travel. Weekend events can start earlier (Saturday and Sunday from about 14:00 or 19:00).
- About **3 event nights a week per group**, and each group's nights differ so the world isn't empty or swamped on one night:
  - **Keystone:** Dynamis Saturday; Sky Tuesday and Thursday.
  - **Yamato:** Sea Wednesday; Dynamis Sunday; Sky Friday (a JP LS on a JP-friendly hour; a setting can move it).
  - **Famiglia:** Sky Monday; Dynamis Wednesday; Sea Saturday.
  - The **Harem hunt crew**: NM hunts on their own two or three nights, plus a **pop exception** for HNMs.
- **Dynamis** respects the 72-hour hourglass reentry: never more than every three days for a group.
- **Kings and HNMs (the exception, wired now, used later):** an `HNM_CAMP` path the hunt crew can use: when an HNM's window opens (Fafnir/Nidhogg, Adamantoise/Aspidochelone, Behemoth/King Behemoth: read their spawn rules from the server's own data, no guessing), the crew may camp it at any hour, with a small number of members (era HNM shells camped with a few people and called the rest on pop). Off unless `HNM_CAMP` is true (default false). Never claim or deny a real player's HNM: if a real player is camping or has claim, the crew leaves it (real players first, as everywhere).
- **Off nights:** members do ordinary things: level other jobs, farm, craft, fish, merit party, sit in town, log out earlier. Not idle in a staging zone all day.
- A small chance (say 10%) a scheduled night is skipped or moved one day ("not enough people tonight"), and attendance under 100% (some members don't show), as real shells.
- A real player who is in that group's linkshell or asks a bot in chat about the next event gets the next slot in plain words ("Dynamis Saturday 8pm, meet in Bastok").

## Settings
`EVENT_SCHEDULE`, plus one string per group so the owner can set the official schedule later without code, for example:
`KEY_SCHEDULE = 'sat 20:00 dynamis; tue 20:00 sky; thu 20:00 sky'`, `JP_SCHEDULE`, `WINDY_SCHEDULE`, `HAREM_SCHEDULE`; `EVENT_SKIP_CHANCE` (10), `EVENT_GATHER_MINUTES` (30); `HNM_CAMP` (false). A bad string logs once and falls back to that group's default. Document all of them in `settings/bots.lua.example` and `BOTS_GUIDE.md`.

Rules: `EVENT_SCHEDULE` false must leave everything exactly as today. No per-tick cost: work out "in a slot" once a minute per group, not per bot per tick. The player way: entry items, hourglasses and travel stay as they are now. A log line when a group's event starts, ends, is skipped or moved, and once a minute while gathering.

Write `JOB_ES_NOTES.md`: each start path found (`file:line`) and how it's gated, the default schedule with sources, the settings, and a test plan (set a slot 5 minutes ahead; the group gathers, allies and enters; outside a slot it doesn't).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.

## Added by the owner: pop notices and drop reservations
**"A player should also request to be notified of upcoming pops to reserve drops."**

Part of `HNM_CAMP` (off by default), for the hunt crew:
1. **Ask to be notified:** a real player sends a hunt-crew bot a tell or linkshell line such as "tell me when Fafnir's up", "notify me for kings", or "stop notifying me". The bot confirms in plain words. The crew then sends that player a tell **when the window opens** ("Fafnir window's open, we're camping in Dragon's Aery") and **on pop** ("Fafnir up! come to the Aery"), and nothing else. Only while the player is online; at most one tell per HNM per window, plus the pop.
2. **Reserve a drop:** the player names an item the HNM can drop ("reserve Ridill", "I want the Aspidochelone's Adaman Hauberk"), checked against that HNM's real drop table in the server data. Reservations are a first-come queue per item. When the player is there for the kill (in the crew's alliance or party at the kill), the crew passes that item so the player can lot it; bots never lot a reserved item. If the player isn't there, their place stays for the next pop (or expires after 3 missed pops or 14 days; say so). One reservation per player per HNM. The player can ask "where am I in line for Ridill?" or "cancel my reservation".
3. A player who asks about a pop the crew isn't camping gets a plain "we're not camping that one".
4. **Storage:** keep requests and reservations across restarts in a module-owned table (for example `bot_hnm_requests`: charid, mob, item, queued_at, misses). Its SQL must be safe to run every update (`CREATE TABLE IF NOT EXISTS`, no plain `INSERT`s), in the bot module's own SQL. Read it at startup and on change, never per tick.
5. **Real players first, as always:** a real player's own claim stays theirs; reservations only cover the crew's own kills.

Add the tells, the queue and the table to `JOB_ES_NOTES.md` and `BOTS_GUIDE.md`, with a test (a player asks to be notified and reserves Ridill; a test pop sends the tells; the bot passes Ridill and the player gets it to lot).
