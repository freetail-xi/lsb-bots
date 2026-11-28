# Job CV: citizens visit other cities and towns (2026-11-28)

This worktree is `grok/job-sync` (55dce9c). Citizens are the lowest-id pool bots (`CITIZENS`, `citizenIds()` in `bot_pool.cpp`, `bot_citizen.cpp`): they live in a home city (`CITIZEN_ZONE`, with `CITIZEN_JEUNO` of them in Lower Jeuno), chat, and are left out of the fresh start. The owner's decision: **"Citizen bots … should visit other cities and towns."**

Build it behind `bots.CITIZEN_TRAVEL` (default false, in `settings/bots.lua.example`):
- Now and then (a per-citizen rhythm, for example one trip every few real hours, set by `CITIZEN_TRAVEL_HOURS`), a citizen visits another city or town: the other nations' capitals, Jeuno, Selbina, Mhaura, Kazham, Norg, Rabao, and Aht Urhgan/Adoulin only if the citizen has the access. It goes the player way, which for a citizen (often high level) is mostly Home Point warps, airships with a pass, or ferries. Stays a while (wanders, shops, sits, chats like at home), then goes back.
- Their chat (`bot_chat.cpp`, `bot_brain.cpp`) can mention the trip and the city's adventuring group: Keystone in Bastok, Yamato in San d'Oria, Famiglia in Windurst, Vanadiel's Harem in Jeuno. That's the "citizens can yap about" part of the owner's group plan. Keep it short and in the citizen's personality.
- Never more than a few citizens away from one city at once (`CITIZEN_TRAVEL_MAX`), so the home city never empties.
- Log: `bots: <name> (citizen) visits <city>` and `bots: <name> (citizen) returns home`.
- With the switch off, nothing changes.

Write `JOB_CV_NOTES.md` (file:line, log lines, how to test alone) and `JOB_CV_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Travel like players where the movement switches are on (walk zone lines, Home Points, chocobos, airships), no silent teleports. Keep the tick cheap: the test server is at about 220 ms per tick with 575 bots online, against a 400 ms tick. Throttle anything new to once every few seconds per bot.
