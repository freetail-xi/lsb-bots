# Job AS (low priority): adapt the bots' auction code to Freetail's storehouse module

Freetail now runs Catmato's storehouse module (`/home/cocien/src/server-grokbuild/modules/storehouse/`, read only): the AH is a server-owned storehouse. Depositing pays instantly and the item stays forever; house items have `seller = 0` and `seller_name = 'Storehouse'`; prices come from `storehouse_prices`. Our `bot_auction.cpp` (AH1/AH2, `JOB_AH1_NOTES.md`, `JOB_AH2_NOTES.md`) was written for a player-to-player AH (listings, fees, sale history, collecting).

Read the storehouse module and its SQL/prices, then make bot_auction work correctly against it, behind the existing `AH_*` switches. Bots sell surplus by depositing (no listing fee or collect step if the storehouse has none), buy what they need from storehouse stock at its prices, respect `AH_PLAYER_RESERVE` and the budgets, and never drain stock a real player might want. Note what the test-server reports show (pending). No changes with `AH_ENABLED` off. Client packets only. Never launch the game. Write `JOB_AS_NOTES.md`.

## First live evidence (test server soak)
```
16:47:02 Jesia takes up auction (surplus) at Southern San d'Oria
16:47:04 Jesia lists 12 Earth Crystal at 600 / Jesia stops auction: listed
16:47:04 [Storehouse] Jesia (663) deposited earth_crystal stack x12 for 1512 gil (stock 0 -> 1)
```
The storehouse paid 1512 gil at once, but bot_auction thinks it posted a listing at 600, and its census says "listed 1 … gil in 0". Treat a deposit as an immediate sale: gil in = what the storehouse paid, no open listing to collect, and the price decision should use the storehouse's prices (storehouse_prices), not the old listing logic. Rules: never launch the game; the manager compiles; write JOB_AS_NOTES.md.
