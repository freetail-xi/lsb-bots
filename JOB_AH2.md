# Job AH2: auction house phase 2, buying

You are working in the lsb-bots module (a C++ module for LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Phase 1 is in `bot_auction.cpp` (selling and delivery-box collection). The design is `git show cocien/job-ah-design:JOB_AH_DESIGN.md`. Read its "Buy, phase 2" and "Phase 2 — buy" sections and follow them, along with the owner's decisions below.

## The owner's decisions (these override the design)
- No starting-gil grant. Bots spend only what they earned.
- Bots buy real players' listings at the going price, which is the median of the last 10 sales.
- Crystals may be bought as craft ingredients.

## What to build
- Add a buy step to the existing auction trip, or a separate buy trip if that's cleaner. Send `Bid` (0x04E) through `send()`, exactly as a client would. Never write `auction_house` or gil directly.
- **Bid price:** the median, never above the phase 1 ceiling, and never raised and retried within a trip. With no sale history, don't buy.
- **Money:** stay above `AH_GIL_RESERVE` (default 10000). Spend at most `AH_BUY_BUDGET` (default 50000) per trip.
- **Real players:** leave at least one of a real player's listings unbought. The design calls this the player reserve.
- **What bots buy,** each behind its own switch and all off by default. Add the switches in this order:
  1. `AH_BUY_MATS`: a missing craft ingredient (`wantedItem`), and only when the bot can't farm it.
  2. `AH_BUY_AMMO`: one stack of `bot.ammoId` before `restock` grants one. If the bid lands, skip the grant. If it fails, keep the grant.
  3. `AH_BUY_GEAR`: the next piece in the bot's gear plan. If the bid lands, `prepare` skips `addItem` for that piece. If it fails, keep the grant.
- **Master switch:** `AH_BUY`, off by default. With `AH_ENABLED` or `AH_BUY` off, nothing in this job runs.
- **Census line:** fill in `bought` and `gil out`. Add log lines: `bots: <name> bids <qty> <item> at <price>`, then either `bought` or `no match`.
- **Settings file:** add every new key to `settings/bots.lua.example` and read each one with `settingOr`.

## Rules
- Work only in this worktree. Don't push. Don't touch `settings/bots.lua`.
- Keep the code style. Phase 1 behaviour must not change when the new switches are off.
- When done, write `JOB_AH2_NOTES.md`: the changes with line numbers, the settings, and a test plan for M1RV.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke the phase 1 build.
