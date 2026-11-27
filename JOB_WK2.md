# Job WK2: walking round 2, from the 13:00 live run (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-grokbuild` (current Freetail). Read `JOB_WK_NOTES.md`, `JOB_MV1_NOTES.md`, `JOB_MV2_NOTES.md`, `JOB_MV3_NOTES.md` and `JOB_ZL_NOTES.md`.

## Live results (c3e9972, 13:00–13:30, 543 bots, MOVE_MISSIONS/TOUCH/WARPS on)
Better: 81 trips (from 582), route failures 193 (from 1038), max 5 trips per bot, 0 errors in the old categories, pearls fixed.
Still to fix:
1. **Pool-bot zone loops** (all key_bot = 0): Mirissa 19, Heleline 18, Ferris 15, Mamaji 13. The 30-minute drop doesn't hold: 13:06:59.359 `Mirissa zone loop (Windurst Waters, East Sarutabaruta, Windurst Waters)` → 13:06:59.827 `Mirissa drops the zone loop for 30 minutes` → the same loop at 13:08:02, 13:09:06 and 13:10:09. Heleline: Southern San d'Oria ↔ East Ronfaure. So the loop isn't (only) `follow`. Trace every caller of `travel()` for a pool bot that isn't in a party: solo/seek camp choice picking a field zone, a town errand (shop, bazaar, craft, fish, gather, AH) pulling it back, logout relocation, citizen paths. Find the two callers that alternate, fix the cause, and make the drop block **every** caller for that bot for 30 minutes (one check inside `travel()` itself). Log the two callers' names in the zone-loop line.
2. **`mission stopped: event not started` (14 of 41 stops):** find why the NPC event doesn't start (the bot arrives mid-zone, it talks before the zone finished loading, a wrong NPC id after the walk, a real player in event, or the talk sent from too far away), and fix it: wait until the bot is fully in the zone and within talk range, then retry the talk twice before stopping.
3. **Stuck walking to Survival Guides:** 13:01:28 `Fenuvi stuck going to a survival guide in Mamook at 219.4,-24.0,-102.6`; 13:01:32 `Sayomu stuck going to a survival guide in Oldton Movalpolos at -260.6,8.0,-55.4`. Use the guide's nearest navmesh point as the walk target (not its exact position), skip a guide that's unreachable after one try (remember it per zone), and never let a touch detour block the mission hop.
4. **Home Point warps cost 0 gil** (10 warps; every HP warp logged `0 gil`, while a Survival Guide cost 1000). Check this server's Home Point teleport cost rules (`scripts/globals/homepoint.lua` or similar, the settings in `settings/default/main.lua`, and any Freetail module) and whether 0 is correct here (e.g. a free same-region warp). If the bot skipped paying when it should have, fix that. Report which it was.
5. **No logs from WK's fixes:** 0 `snap`, 0 `next-best`, 0 `route out` lines in 30 minutes, and no backoff line, although trips per bot fell, so the backoff works. Make each of those paths log once per occurrence (rate-limited per bot), so the next run shows whether they run.
6. **Tick cost:** the worst tick was 765 ms (with walking on), against 427 ms with walking off. Profile the walking path (route planning, `guardWalk`, navmesh queries, the touch detour check, the warp menu) and move anything heavier than O(1) per tick off the tick or behind a per-bot cooldown. Plans must be cached; navmesh path queries at most one per bot per second.
7. **New error, once:** `CLuaBaseEntity::delItem: Shipegishepige kept item in slot N`. Find which bot path calls `delItem` on an item the bot doesn't hold (shop sell, trade, quest turn-in, purge) and guard it.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- No behaviour change with the switches off, except fixes 1 and 7, which are bug fixes.
- Bots act only through client packets. Never launch the game client. You cannot compile here; the manager compiles after you.
- Write `JOB_WK2_NOTES.md` (each root cause with `file:line`, each fix with line numbers, and the Home Point cost finding).
