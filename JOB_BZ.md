# Job BZ: crafter, fisher and gatherer bazaars in Jeuno (2026-11-26)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-bz-bazaars`, on top of every
job so far, including SH (NPC shopping: `bot_shop.cpp`, `bot_shops_data.h`). Server source: `..\freetail-server`
(read only).

Implement **phase 1 of `JOB_EG_DESIGN.md`** (in this folder; read sections 1, 5, 7 and 8 first). `JOB_AH_DESIGN.md`
is here too for the pricing ideas it shares; do NOT build any auction house code in this job.

## Owner decisions that apply
- Bots get no starting gil. They earn it: SH's NPC selling, and now bazaar sales.
- Everything is off by default behind its own setting, and must be safe on a server where it is off (Freetail).

## Do (phase 1 only)
1. Setting `BAZAAR` (default false, read with `bots::settingOr`). When on, a free bot that has finished a fishing,
   crafting or gathering trip with sellable output may take a **bazaar sit** as a Z1 activity (add it to the picker,
   the census line and `ACTIVITY_WEIGHTS`), instead of SH's NPC sell when the output is worth more listed.
2. Travel to Jeuno with the existing `travel`/walk: **fishers to Port Jeuno, crafters and gatherers to Upper Jeuno**
   (design section 5 has the spots; Lower Jeuno is for the later farm parties, Ru'Lude stays clear). Pick a free spot
   in a short row so sellers don't stack; keep 8+ yalms from any NPC and off zone lines. Log the spot so it can be
   checked in game.
3. Set up the bazaar exactly as a client does (design section 1): 0xDE comment (`BAZAAR_MESSAGE`), 0x10B open price
   menu with `AllListClearFlg` 0, 0x10A per slot, 0x109 close. Never list Ex, currency, equipped or kept items (SH's
   keep-list plus fishing/craft tools and the bot's own craft materials), and leave at least 3 free slots.
4. Price (design section 5): floor `BaseSell`; then median of the last 10 completed `auction_house` sales for that item
   (`sale` > 0); else `BaseSell * BAZAAR_MARKUP` (default 4). If another bazaar in the same zone (bot or player) has
   the item above the floor, 1 gil under it, never under the floor. Never above 40 x `BaseSell` when `BaseSell` > 0.
5. Sit `BAZAAR_SIT_MINUTES` (default 120; the design calls it ENDGAME_SIT_MINUTES, use the BAZAAR_ name) or until
   sold out, then clear prices (0x10B / 0x10A price 0 / 0x109) only if the bot is leaving the zone for good, else
   leave them; go back to the free-bot picker. A party invite still interrupts (finish, then accept).
6. While sitting with a price set: exempt from session logout and rotate (like citizens in `canEndSession`), and from
   SH's sell and the bag purge for priced stacks. The empty-server drain (LG) still logs everyone out.
7. Log: `bots: <name> opens a bazaar at <zone> (<n> items)`, `bots: <name> sells <n> <item> by bazaar to <buyer> for
   <gil>g` (read from inventory/gil change, no packet parsing needed), `bots: <name> closes the bazaar: <reason>`.
   Add `bazaar <n>` to the free-bot census.
8. Settings in `settings/bots.lua.example`: `BAZAAR = false`, `BAZAAR_MARKUP = 4`, `BAZAAR_SIT_MINUTES = 120`,
   `BAZAAR_MESSAGE = "Selling."`.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `bot_shops_data.h`, `..\freetail-server`, or other folders. No git commands that change anything.
- Same packets a real client sends; never set `char_inventory.bazaar` or gil directly.
- No farm parties, no lotting, no AH, no NMs (later phases). Don't change party behaviour, camps, job change or chat.
- Keep per-tick cost low: the price lookup once per sit, cached.
- Write `JOB_BZ_NOTES.md`: each change (file:line), a test plan for M1RV (log lines; a real player opens a bot's
  bazaar in Upper/Port Jeuno and buys one; SQL to check the seller's gil and `char_inventory.bazaar`), and an
  "Assumptions" list (especially the Jeuno spots, which need an in-game check).
