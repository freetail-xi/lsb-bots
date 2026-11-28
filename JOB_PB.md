# Job PB: parties form where players form them (2026-11-27)

Module: the bot chain. Read `JOB_Y_NOTES.md` (camp table `bot_camps_data.h`), `JOB_V_NOTES.md` (party builder: `beginRecruit`, `formParties`, `startHeadOut`, `bot_module.cpp` ~1465–1930) and `JOB_MV1_NOTES.md` (walking).

The owner, playing on the test server: **"a level 10 bot just invited me to a party in West Ronfaure, that's a starting zone and the bot should be forming parties in the dunes."**
Today: the camp table sends 6–15 to La Theine (102), Konschtat (108) and Tahrongi (117), and starts Valkurm Dunes (103) at 11. The builder recruits wherever the leader stands and heads out afterwards.

Fix, era-style:
1. **Camp bands:** party camps start at Valkurm Dunes from **level 10** (Valkurm 10–18 or so, then Qufim, Jugner/Batallia, the Crawlers' Nest, Garlaige and so on, per the existing table above 18). The starter-adjacent zones (La Theine, Konschtat, Tahrongi) are for **solo and duo levelling below 10**, not party camps. Re-check the whole table against classic bg-wiki party-levelling ranges and fix the bands (cite them).
2. **Where parties form:** a bot looking for a party first travels to the **gathering spot for its camp band**, the way players do (Valkurm parties gather in Selbina and at the dunes' entrance; Qufim and Jeuno-area camps in Lower Jeuno and the Qufim entrance; per band, as a small table), and only recruits there. A recruit invite goes to bots in that gathering zone (or heading there); a real player gets invited only if they're in that zone or the camp zone, or ask.
3. Travel to the gathering spot uses the existing movement (MOVE_* rules when on).
4. A bot below 10 solos or duos in its starting area as now; it doesn't recruit full parties there.
Rules: no master switch (it's a behaviour fix), client packets only, real players first, never launch the game, the manager compiles. Write `JOB_PB_NOTES.md` (the new band table with sources, the gathering table, each change with `file:line`).
