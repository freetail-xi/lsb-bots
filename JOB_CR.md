# Job CR: starter-zone crowd: logins spread across nations (fresh start, Job G) (2026-11-28)

This worktree is `grok/job-sync` (55dce9c). Read `FS_DESIGN.md` (copied here), section 5 and section 4 "Job G". **The owner overrode part of the design:** crowding is solved on the server side with more non-beastmen mobs and faster respawns (a separate `starter_mobs` server module), **not by pacing bots.** So don't hold bots back from playing. Build only what spreads them sensibly:
- `bots.CROWD` (default false, in `settings/bots.lua.example`), forced on by `FRESH_START`.
- At fresh-start logins, spread nations: no more than about a third of the online level-1 bots in one nation's two starter zones at once. Extras wait a few minutes in the login queue, not forever. Use both starter zones of each nation (West and East Ronfaure, North and South Gustaberg, East and West Sarutabaruta).
- Below `SOLO_BELOW`, bots solo in a starter zone even with no real player there (`SOLO_ACTIVE` behaviour), spread over the camps of both zones, and they don't stack on one mob (claim checks stay cheap: use the once-per-zone mob snapshot).
- From level 10 the PB party bands already move them to the Dunes. Don't change PB.
- Log in the hourly census: `bots: crowd <nation>: <n> in starter zones (<zone a> <n>, <zone b> <n>)`.
- With the switch off, nothing changes.

Write `JOB_CR_NOTES.md` (file:line, log lines, how to test alone).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Travel like players where the movement switches are on (walk zone lines, Home Points, chocobos, airships), no silent teleports. Keep the tick cheap: the test server is at about 220 ms per tick with 575 bots online, against a 400 ms tick. Throttle anything new to once every few seconds per bot.
