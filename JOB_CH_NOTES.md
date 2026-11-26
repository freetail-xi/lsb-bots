# Job CH notes

Bots now answer a real player's congratulations after a level-up, and an unnamed `/say` from someone standing on top of one party. Anything further away still uses the old optional reply.

## Changes

- `bots.h:278` — `Bot` remembers `levelSeenSet`, `levelSeen`, and `leveledAt` (when `GetMLevel()` last rose). The first reading is not a level-up.
- `bot_module.cpp:901` — each tick, before `think`, the current level is stored once. After `think`, a higher `GetMLevel()` sets `leveledAt`. A drop only updates `levelSeen`, so the next rise still counts. No server hook.
- `bot_chat.cpp:114` — `kLevelCheer` is 60 seconds, `kSayRange` is 50 yalms (how far a `/say` packet travels), `kCloseSay` is 6 yalms.
- `bot_chat.cpp:951` — an optional reply that loses the chattiness roll logs `passes on an optional reply`.
- `bot_chat.cpp:1292` — a party or tell that is a congratulation is answered here, before the order parser and the party brain. Linkshell is not included.
- `bot_chat.cpp:1380` — `isCongrats`: whole words, case-insensitive, via `saysPhrase`: grats, gratz, gz, congrats, congratulations, nice ding, ding. Punctuation is fine (`grats!`).
- `bot_chat.cpp:1386` — the speaker must be within 50 yalms of that bot, or in its party (so party chat and a party member's shout count from anywhere).
- `bot_chat.cpp:1400` — among bots who heard the line and levelled in the last minute, the most recent one is chosen. Citizens are left out.
- `bot_chat.cpp:1440` — that bot gets a non-optional `ask`. The note is `They're congratulating you on reaching level N.` A shout is answered by tell, same as other shouts. One other party member who heard it may chime in with an optional `ask` (the PASS line, chattiness roll).
- `bot_chat.cpp:1476` — unnamed `/say`: a citizen within 6 yalms still answers first, and still refuses a line `sayAddressedToOther` aimed at someone else.
- `bot_chat.cpp:1509` — unnamed `/say` within 6 yalms of exactly one bot party, or exactly one free bot, and no other real player closer to those bots: the nearest bot answers.
- `bot_chat.cpp:1641` — `/say` and `/shout` run the citizen check, then congratulations, before the old named-reply path. A line that names a citizen stays on the citizen rules.
- `bot_chat.cpp:1768` — close-range `/say` is a non-optional answer (no "wasn't said to you / PASS"). A party invite from that same line is still sent. Past 6 yalms, or more than one party that close, the old optional replies stay (`bot_chat.cpp:1794`).

Debug lines, so the next test can see which rule fired:

- `by level-up congrats`
- `by level-up congrats, party chime`
- `by citizen`
- `by close range`
- `by optional`
- `passes on an optional reply`

Tells, party chat, and linkshell are unchanged except a congratulation in say, shout, party, or tell. Bot `/say`, `/shout`, and `/yell` still get no answer. Invites are unchanged.

## Test plan (M1RV)

Log level has to include debug. Stand next to one bot party, not in it, with no other real player closer to them.

1. Wait until one bot levels. Within 60 seconds, `/say` `grats` (or `grats!`, `gz`, `congrats`).
   - That bot answers every time. The gateway gets a request.
   - Debug: `by level-up congrats, level N`.
   - The prompt note is `They're congratulating you on reaching level N.` There is no "wasn't said to you / PASS" line on that reply.
   - If another bot in that party also heard it, at most one may add an optional line (`party chime`). They might pass on it.
2. `/say` `hi` about 3 yalms from that one party.
   - The nearest bot answers, non-optional, no PASS line.
   - Debug: `by close range`.
3. `/say` `hi` about 15 yalms from the party.
   - Same as today: up to two bots may answer, each only if the chattiness roll hits, and the prompt tells them to PASS if it wasn't for them.
   - Debug: `by optional`. If the roll misses: `passes on an optional reply`, and the gateway gets no request from that bot.
