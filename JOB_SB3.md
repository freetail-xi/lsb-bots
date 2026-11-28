# Job SB3: load caps per map process (scaling stage B3) (2026-11-28)

This worktree is `grok/job-sync` (a555eb4). Read `SCALE_DESIGN.md` (copied here), section 3 and section 6 (b) **B3**: "Replace the zone-count share (`bot_pool.cpp` ~425) with a cap per process written in the settings. Keystone and JP counts are a share, not N copies of 25 and 18. Each process's `bots: tick` line stays under the A5 bar. Key bots are not all in one city."

The cohorts now are Keystone (key_bot 1, Bastok), Yamato (2, San d'Oria), Famiglia (3, Windurst) and Vanadiel's Harem (4, Jeuno); citizens (`CITIZENS`); BST cards. The owner's population target is 1,000–5,000 online on Cat's host (about 32 cores, 128 GB). Whether Freetail splits into several map processes is undecided, so this must be **off by default and change nothing on one map.**

Build:
- `bots.MAP_CAP` (default 0, meaning use today's rule) in `settings/bots.lua.example`: the most bots this map process keeps online. A map reads its own value. Document how each process gets its own settings (a per-port key such as `MAP_CAP_54230`, or whatever the module already uses for split mode; check `splitMode()`/`zoneLocal()` and `JOB_W_NOTES.md`).
- Each cohort is logged in on the process that serves its home city (and the Harem on Jeuno's), never duplicated across processes. A cohort's online count is a share of its roster (`KEY_BOTS_ONLINE` and so on), and those cohort bots count toward that process's cap, or sit outside it, as they do today: keep the current meaning and document it.
- Pool bots are spread by the zones each process serves, under its cap. Citizens stay with their home city's process.
- Hourly census: `bots: map <port> cap <n>: <online> online (<pool> pool, <cohort> cohort, <citizens> citizens)`.
- With `MAP_CAP` at 0 and one map, nothing changes.

Write `JOB_SB3_NOTES.md` (file:line, how to test on one machine with two map processes, risks).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors.
