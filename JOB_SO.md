# Job SO: one bot's bag sort takes 200–250 ms (2026-11-28)

This worktree is `grok/job-sync` (bad619f). On the test server (sync12, 579 bots online, ticks about 83 ms on average) the worst ticks line up with slow-step lines from the bag sort:
`took 211–248 ms: sort for <bot>` (Azalais, Hommukuhimmoku, Winnie, Calias), 4 times in an hour. One bot's sort costing a quarter of a second is a spike any player would feel. It is `sortBags` (`bot_gear.cpp`), run from the upkeep block (`bot_module.cpp`, `timed("sort", ...)`).

1. Find what makes one sort that slow: one SQL write per moved item (`charutils::SaveCharInventory`/`UpdateItem` per slot), a nested move loop, every bag scanned, packets per move, or something else. Read the server's own sort (the 0x03A sort packet handler and `charutils`) to see how a player's sort is done.
2. Make it cheap: do the moves the way the server's sort handler does (one pass, batched or single DB write), cap the moves per call (finish over several upkeep passes), and run it only when the bag actually changed (a gear or inventory stamp).
3. Keep the same result a player would see (items in order, nothing lost).
4. Write `JOB_SO_NOTES.md`: the cause (file:line), the fix, and the expected cost.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- **The server sources and the build tree are read only.**
- Never launch the game client. You can't compile here; the manager compiles and will send you errors.
