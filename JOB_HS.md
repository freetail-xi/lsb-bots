# Job HS: bots stuck walking out of a city after a homepoint

Base: `grok/job-sync` at c0017ff (sync37, live on the test server). Work only in this worktree. Other work (audit batch 2) is touching `bot_route.cpp` and `bot_move.cpp` in parallel, so keep this change small and local.

## Background

Test server log (`/home/lsb/freetail/log/map-server.log` on the test host), Dec 1 from 14:55. Two examples, Yayakiri and Rosara, both nation 0 and levels 5–7:

1. The bot dies in East or West Ronfaure and homepoints to Southern San d'Oria.
2. It logs `walks toward West Ronfaure to level`, then `walks to zone line z6e2`.
3. **Crystal detour:** before the gate it detours to touch the home-point crystal. It logs `stuck going to a crystal in Southern San d'Oria at -87.2,1.0,-68.2` (or `43.2,2.0,-36.8` on the east side) with `snap zone line z6e2 to the mesh at -113.4,-0.2,-57.4` (z6e0: `113.5,-0.2,-57.4`).
4. **Gate:** about 30 s later it logs `stuck going to starter … at -113.4,-0.2,-57.4`, then `route failed (starter): stuck`.
5. **Retry:** `takes up solo (starting area)`, then the same two stucks, then `route failed (solo): stuck`, then `stops solo: no starting area`. This repeats every ~4 minutes until a relog puts the bot straight into the field.

Stuck counts per hour:

| Window | Crystal stucks | All stucks | Online |
| --- | --- | --- | --- |
| Before sync36 | 5.1 | 74 | ~484 |
| After sync36 | 25–41 | 57–150 | ~784 |

The after-sync36 windows are short and include a login rush.

Top crystal spots:
- Southern San d'Oria `-87.2,1.0,-68.2` ×5
- Southern San d'Oria `43.2,2.0,-36.8` ×4
- Upper Jeuno `-100.0,0.0,168.6` ×3
- Windurst Woods `105.9,-5.0,-54.9` ×2
- Windurst Woods `-92.0,-5.0,60.5` ×2

## Do

1. **Find why the walk sticks**, from the log and the code (the touch leg in `bot_route.cpp` around the `"a crystal"` label; `guardWalk` in `bot_move.cpp`; the zone-line snap). Candidates:
   - the homepoint landing spot is off the navmesh or on a platform;
   - the crystal's stand point is off the mesh;
   - the zone-line snap point is unreachable from where the crystal leg left the bot;
   - crowding;
   - sync36's stall changes in `guardWalk` (the `footAt` / `footPrev` / `walkOn` logic). Check this one honestly, given the rate jump.

   Report what the log proves.
2. **Fix the cause.** If a crystal stand is unreachable, remember the miss per zone or per crystal, the same way `missGuide` does for guides, and don't detour there again.
3. **Break the loop.** When a starter or solo walk out of a city fails as `stuck` twice in a row from the same zone, fall back to the existing instant `travel()` used by the starter walk (the owner allowed that for stranded low-level bots in sync37). Log one line. No new teleport paths beyond that existing call.
4. **Fix the stop reason.** A failed route is `stops solo: route stuck`, not `no starting area`.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` and follow it.
- These are bug fixes, so no new setting is expected.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with `build_worktree` until BUILD OK, self-review twice (/review-bugbot and bot-reviewer), fix, and build again.

## Deliverables

- The code changes.
- `JOB_HS_NOTES.md`: the cause with log evidence, what you changed with file:line, what you couldn't verify, "Self-review", and the log lines to watch.
