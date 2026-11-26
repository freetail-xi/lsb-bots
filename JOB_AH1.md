# Job AH1: auction house phase 1, bots sell and collect (2026-11-26)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-ah1-sell`, on top of every
job so far, including SH (NPC shopping, `bot_shop.cpp`) and BZ (Jeuno bazaars, also in `bot_shop.cpp`). Server source:
`..\freetail-server` (read only).

Implement **phase 1 of `JOB_AH_DESIGN.md`** (in this folder; read all of it first, it cites the server code): bots list
their surplus on the auction house and collect sale gil and expired returns from the delivery box. **No buying** (that
is phase 2, a later job).

## Owner decisions (2026-11-26), which override the design where they differ
- **No starting gil.** Do not add `AH_START_GIL` or any gil grant. A bot without the fee simply doesn't list (log once).
- **Crystals may be listed** (the design said keep them). Keep `AH_KEEP` of the crystals the bot's own craft needs,
  list the surplus like any other item.
- Bots will later buy from real players at the median (phase 2); nothing to do here, but don't block it.
- The feature must be **off by default** (`AH_ENABLED = false`, read with `bots::settingOr`) and inert on a server that
  never turns it on, so Freetail can switch it on later with that one setting.

## Do (design sections 3, 4, 6, 8 and phase 1 in 9)
1. A new free-bot activity `Auction` in the Z1 picker (census, `ACTIVITY_WEIGHTS` key `auction`), gated on
   `AH_ENABLED`, rate-limited by `AH_TRIPS_PER_MINUTE` and `AH_TRIP_MINUTES`.
2. Trip: city with the auction-house zone flag (nation market or Lower Jeuno, loaded or by handoff) -> walk to an
   `Auction_Counter` -> empty the delivery box (0x04D PostOpen / Recv / Get / PostClose) -> list one stack or single
   (0x04E AskCommit then LotIn) -> leave. Same client packets, through `send()`; never write `auction_house` or gil.
3. What to list / keep / how many / price / relist: design section 4, with the crystal change above. Price = median of
   the last 10 completed sales (same item and stack flag), else `BaseSell * AH_NPC_FACTOR`, floor `BaseSell *
   AH_PRICE_FLOOR_MULT`, ceiling `BaseSell * AH_PRICE_CEILING_MULT`, no undercut, never under a real player's newest
   sale. Do not read open floors (`buyer_name IS NULL` prices).
4. Interplay: decide between AH, bazaar (BZ) and NPC sell (SH) for the same stock in one place, with a comment: AH when
   a history or a BaseSell floor exists and caps allow, bazaar for what BZ already handles, NPC sell for the rest. The
   bag purge and SH's sell must not take stock an auction trip is about to list (design section 4, "The bag purge").
5. Guards: `AH_LISTINGS_PER_BOT` 2, `AH_LISTINGS_PER_ITEM` 3, `AH_LISTINGS_TOTAL` 400, `AH_FEE_RESERVE` 1000, `AH_KEEP`
   3, and the AH census line every `AH_CENSUS_MINUTES` (logged even when off, so a quiet house is visible).
6. Logging: `bots: <name> lists <n> <item> at <price>`, `bots: <name> collects <gil>g from the delivery box`, failures
   with the reason (fee, cap, no slot, zone).
7. Settings in `settings/bots.lua.example` with the defaults from design section 6 (phase-1 ones only), `AH_ENABLED =
   false`, plus `auction = 10` in `ACTIVITY_WEIGHTS`.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `bot_shops_data.h`, `..\freetail-server`, or other folders. No git commands that change anything.
- No buying, no pricing tricks beyond the design, no farm parties.
- Keep per-tick cost low: history queries once per trip, cached.
- Write `JOB_AH1_NOTES.md`: each change (file:line), a test plan for M1RV (log lines; give one bot gil on the test DB
  and a stack to sell; a real player sees the listing in the AH and buys it; SQL on `auction_house` and
  `delivery_box` before and after; expiry return), and an "Assumptions" list.
