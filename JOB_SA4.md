# Job SA4: no bot-to-bot position packets in a zone with no real player (scaling stage A4) (2026-11-28)

This worktree is `grok/job-sync` (b2cc1e9, sync10). Read `SCALE_DESIGN.md` (copied here), sections 1–2 and section 6 (a) **A4**. At 1,000–5,000 bots, most zones have bots and no real player. The server still builds and queues entity update packets (positions, animations, chat, status) between bots in the same zone, and bot sessions have no client to read them.

Build:
- `bots.QUIET_ZONES` (default false, in `settings/bots.lua.example`): in a zone with no real player, bots don't generate or queue packets for other bots. Find where the cost is: the zone's spawn lists and `SpawnPCList`/`SpawnMOBList` updates, `PushPacket` into bot sessions, char update packets, `charutils`/`zone_entities` update loops, the bot's packet list (`PChar->clearPacketList` vs `popPacket` in `think`). Choose the safest cut: drop packets queued to bot sessions at the source, or skip the update loops for bot-only zones. The bot module already reads some packets from its own list (chat, join requests, call for help in `think`), so those keep working.
- When a real player enters the zone, they still see every bot correctly: positions, equipment, animation, status. Test this carefully in the notes: the spawn-in path for a player arriving must not depend on the skipped updates.
- A `packets` tick-profile bucket, or a once-a-minute `bots: quiet zones: <n> zones, <m> packets skipped`.
- With the switch off, nothing changes.

Write `JOB_SA4_NOTES.md` (where the cost is, file:line in server and bot code, the cut, the risks, how to measure).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result (the soak is at about 230 ms per tick with ~580 bots; the target is 1,000 to 5,000 bots online).
- Read the server code you change behaviour around in `/home/cocien/src/server-grokbuild/src` (read only).
