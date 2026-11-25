# Job W2: a split-map handoff must keep the bot's party (2026-11-25)

Job X found a real bug in Job W. Read the "W handoff keeps the `accounts_parties` row" section of
`..\lsb-bots-job-x\JOB_X_NOTES.md` first: it has the file/line evidence and a proposed fix.

Short version: `accounts_parties.charid` references `accounts_sessions.charid` with `ON DELETE CASCADE`
(`..\freetail-server\sql\accounts_parties.sql`). `handoff` deletes the session, and the arrival login's
`enterZone` deletes it again, so the party row is gone and `ReloadParty` (inner join) has nothing to load.

Do:
1. In `handoff`, keep the `accounts_sessions` row: update it to the destination process's address/port instead of
   deleting it (mirror what `SendToZone` / `updateSession` do in `..\freetail-server\src\map\utils\charutils.cpp`).
2. On the arrival login (the `claimArrival` path into `enterZone`), do not delete and re-insert the session for a bot
   that arrives by handoff; update it in place, so the cascade never fires. Normal logins keep their current behaviour.
3. Expired handoffs (60 s) and failed arrivals still clean up: the session is deleted then (that cascade is wanted),
   `owner_port` 0, `handoff_zone` 0.
4. Single-process mode (no split) must be byte-for-byte unchanged in behaviour.

Only edit this module's files (bot_*.cpp, bots.h). Never touch `..\freetail-server`. No git commands that change
anything. Then append a section "## W2" to `JOB_W_NOTES.md`: what changed, line by line reasons, and an updated
test step 3 ("Walk across") that checks the bot is in the party on the destination without a re-invite.
