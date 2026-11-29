# Job NJ: a bot that starts a new job levels it the player way (2026-11-28)

The owner, in Lower Jeuno: **"There's a lvl 1 Benedicte in the harem in Jeuno. This is wrong too."**

Log (sync16):
```
22:45:02 bots: Benedicte logged in for 87 minutes (1000 online) (login:3901)
22:45:02 bots: Benedicte diary: logged in at Lower Jeuno
22:45:03 bots: Benedicte changes job BRD48/WHM50 -> RDM1/WHM50 (extra) (takeJob:2958)
```
then she stands in Lower Jeuno as RDM1. She's a Harem member (Jeuno home).

Wrong, era-wise:
1. **Showing WHM50 as a support job under a level-1 main.** The server caps a support job's level at half the main's (and needs the main level 18 or so for a sub at all: check the server's rules in `charutils`/`jobs` and `settings` `main.SUBJOB*`). Find whether that's display only (the bot's own log/fmt, what `/check` and the party list show) or the bot sets something the client shows wrong. Check the real state the server holds. A level-1 job with a sub must follow the server's cap; if the bot code sets sub levels itself, fix it.
2. **A level-1 job in Jeuno.** A player changing to a new low job either goes to a starter area to level it or doesn't change in Jeuno at all. A bot taking an "extra" job (`takeJob` ... `(extra)`, bot_ai.cpp/bot_goals.cpp; find the caller) must plan the levelling: travel (normal movement) to that job's starter area or the band's solo zone, level there like any low bot, and only come back to group life at the band where it can party (PB's gathering rules).
3. **Group members** (Harem, Keystone, Yamato, Famiglia): a low extra job takes the member out of the group's idle gather and events until it's levelled, or the member keeps the main job while in the group's home city. Pick the one that looks like real players and say why. A Harem bot's NM hunt or party shouldn't include a level-1.
4. Choose an extra job's gear for its level (a level-1 RDM in level-48 BRD gear is wrong if the server allows it at all).

Don't touch: PB2 (party forming), HP (Harem fight), PF (follow), HH (help), ES (event schedule), TL (city life), LC (level cap).

Write `JOB_NJ_NOTES.md`: the cause (`file:line`), each change, and a test (a level-48 group bot that takes a new job leaves Jeuno for a starter area, levels there, and never shows a sub higher than half its main).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.
