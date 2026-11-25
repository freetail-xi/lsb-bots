# Job X: check the unchecked assumptions in Jobs V and W against the real server source (2026-11-25)

This is a **read and report** job. Do not edit any .cpp/.h/.lua file. Write one file: `JOB_X_NOTES.md` in this folder.

Code to check:
- Job V (party builder): this folder (`cocien/test-batch-v`), and Grok's notes in `JOB_V_NOTES.md` here.
- Job W (multi-map): `..\lsb-bots-job-w` (branch `cocien/job-w-multi-map`), notes in `..\lsb-bots-job-w\JOB_W_NOTES.md`.
- Server source (LandSandBoat, the freetail fork): `..\freetail-server` (read only, do not touch). `src/map/...`, `data/...`, `sql/...`, `scripts/...`.

Both notes files end with an "Assumptions" list of things that were not checked. For **every** assumption in both lists, look it up in `..\freetail-server` and report one of:
- **CONFIRMED**: quote the file and line(s) that prove it.
- **WRONG**: what the server actually does, file and line(s), and the smallest fix in our module (show the change as a short diff or exact replacement; do not apply it).
- **CAN'T TELL**: what you looked at and why it doesn't settle it, and what test on the server would.

Cover at least these, because they can break behaviour outright:
1. V's neighbour zone list (Sandy 230-233 → 100, 101, 102, 140; Bastok 234-237 → Gustaberg/Zeruhn; Windurst 238-242 → Sarutabaruta; Jeuno 243-246 → 105, 110, 119, 120). Check each id against the zone enum / `zone_settings` sql. List every wrong id with the right one.
2. A cross-zone party invite sent with targid 0: does the server deliver it, and does the bot's accept run?
3. What `requestedZoneChange` / the zone-change path does with the destination and position `travel` passes.
4. `GP_CLI_COMMAND_GROUP_BREAKUP` from the leader: are all members dropped back to unpartied (in memory and in `accounts_parties`)?
5. W: `CZone::config_` access, `GetPort()`, `zoneutils::GetZonesAssignedToThisProcess(IPP(0,0))` returning every row, `GetZone` null for another process's zone, `PopMember` vs `RemoveMember` and the `accounts_parties` row, `ReloadParty` joining `accounts_sessions`.
6. W: `db::preparedStmt` / `CheckedQuery` only taking string literals, and `rowsAffected()` meaning changed rows (MariaDB client flag).
7. Anything else in either code that calls a server function in a way you can see is wrong (wrong argument order, a function that doesn't exist in this server version, a packet that doesn't exist).

Finish `JOB_X_NOTES.md` with a short table: assumption | verdict | fix needed (yes/no). Keep it plain and specific. No praise, no summary of what V/W do.
