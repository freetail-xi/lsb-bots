# Job Z0: split detection ignores zone 0 (2026-11-29)

M1RV ran a two-map split on the test server (SCALE_DESIGN.md stage B1): map A on port 54230 with 294 zones, map B on 54232 with Bastok and Konschtat. Finding:
> Zone 0 ("unknown") is created on **every** map process, and its zoneport (54230) made map B see mixed ports. It fell back to single mode with cap 921 and mapPort 0, so it could log bots into zones it doesn't serve. The workaround is setting zone 0's zoneport to 0, which `note()` ignores.

Fix: in the split detection (`bot_pool.cpp`, the `note` loop and anything else that groups zones by port), skip zone 0 and any zone that isn't a real playable zone.
- If a map **does** see mixed ports for its own zones after that, it must not fall back to "single mode with the full cap" silently. Log one clear error naming the zones and ports, and pick the safe side: serve only zones whose port matches this process's own port, and use this port's `MAP_CAP_<port>`.
- Also check: everywhere a bot is placed or logged in, the zone must be served by this process (`zoneutils::GetZone` is not null, or the port matches). Name each place with `file:line`.

Write `JOB_Z0_NOTES.md` with the change and a test: zone 0 at port 54230 with two maps, where map B still reports split mode with its own cap.
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.
