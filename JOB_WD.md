# Job WD: sync10 watchdog kill at a Vana'diel day rollover, and two churn loops (2026-11-28)

This worktree is `grok/job-sync` (a555eb4: sync10 `b2cc1e9` plus SA4, which is off by default). On the test server, sync10 (LF, TK2, HN, HL, BS3, RT, CV, CR on top of sync9, with CITIZEN_TRAVEL, MOVE_SHIPS and BST_SOLO on) was killed by the server's inactivity watchdog (one main tick of 2000 ms or more) at 06:09:40, after 56 minutes up. It wasn't heap corruption: the malloc checker reported nothing.

- The tick lines just before were normal: 06:06 237 ms, 06:07 215, 06:08 206 (worst 324). So it was **one runaway tick**.
- The breadcrumb right before the watchdog: `Vana'diel day tick... (current tick: 1385)`, then `Player playtime saving finished`, then the 2 s trigger. So the stall came **at a game-day rollover**. sync9 lived through about 3 rollovers in 2:48 without this.
- After the kill, the breadcrumb shows the zone pass listing about 60 mobs in one zone.
- **Churn loop A** (06:09:00–06:09:49): Dipudapu (Famiglia, key_bot 3) logged `pauses a mission walk for a job quest` -> `job quest stopped: no source for item 940` -> `mission trip started (owns movement)` **87 times in about 45 s**. The job-unlock and nation-mission runners take the shared `bot.mission` trip from each other every tick. 'No source' should back the job quest off for an hour, and it doesn't.
- **Churn loop B** (same window): `Kord equips Clipeus` **85 times**, and likewise Gevviguvvo and Mawwamowwo (Clipeus), Yayanoto (Mandraguard), Yuuho (Metal Slime Shield), Kezhra. Each one re-equips the **same shield about every 0.5 s**. Either the equip never sticks (the shield isn't allowed with the main weapon, the job, or the slot, so the server refuses it), or the 'already wearing it' check is wrong: TK2's owned-gear cache and wear clock, `wearOwned`, BS3's charm-staff swap, or EQ's shield plan.

## What to do
1. Fix loop A so a 'no source' stop backs the job quest off as designed and the mission walk keeps the trip. Check the same pattern for the subjob quest, limit breaks, expansion jobs (XJ), BST unlock and pool missions (PE).
2. Fix loop B: find why the same shield is re-equipped every tick or two, make an equip that didn't land back off (and log once why), and make 'already wearing' correct.
3. The day rollover. Read what the server does on the Vana'diel day tick (`/home/cocien/src/server-grokbuild/src/map`: `vana_time`, the day tick task, `OnGameDay`, `charutils` playtime save, guild and shop resets, conquest), and find anything in the bot module that reacts to the new day or hour on the same tick (HN/HL Harem era windows, RT ship schedules, CV citizen trip scheduling, the TK2 stagger clock, BS3 census, daily resets, `vanadiel_timestamp()` boundaries, `% every` maths that could loop). Make sure no bot code does O(bots × something) work, or a loop that can run long, on that tick. If the server's own playtime save for about 580 bot characters is the bulk, find a way to keep bot characters out of it, or spread their save, without breaking their data.
4. Write `JOB_WD_NOTES.md`: the cause of each (file:line), the fix, and what to watch at the next rollover.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors.
