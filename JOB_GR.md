# Job GR: bots get gear, ammo and materials the way players do (PLAYER_ITEMS) (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`.

## The owner's rules
- "Bots should get the items the same way players do." No grants: no code or SQL that creates an item in a bot's inventory.
- "As of right now the bots are not to use the AH in Freetail." `AH_ENABLED` stays false there, so **no path may depend on the auction house**. The AH paths stay as they are, behind their switches, for later.

## What exists today (find and cite each)
`settings/bots.lua.example` says "AH_BUY false means no bids. prepare and restock keep granting gear and ammo", "AH_BUY_AMMO … before restock grants one" and "AH_BUY_GEAR … A miss still grants it". `bot_gear.cpp` (`prepare`, restock, the gear plan; `auctionGrantLate` at ~1290) and `bot_auction.cpp` (`auctionGrantLate` ~1272) hand bots gear and ammo. Find **every** place a bot gets an item without a player action (gear, ammo, food, tools, crystals, rods, bait, pickaxes, hatchets, sickles, materials): `addItem`/`AddItem`, `charutils::AddItem`, `itemutils` creations, direct inventory or SQL writes.

## What to do, behind `PLAYER_ITEMS` (default false)
With `PLAYER_ITEMS` on, no grant path runs. Instead, for each item the bot wants, use the first player way that works:
1. **NPC vendor** that really sells it on this server (the existing SH shop code and `bot_shops_data.h`), with the bot's own gil.
2. **Crafting** it with the existing craft code, if the bot has the skill and the materials (or can gather them).
3. **Gathering** (HELM: mining, logging, harvesting, excavation; fishing) with the existing code.
4. **A mob drop**: hunt a mob of the right level that drops it (the existing hunt/camp code and the server's droplists; no new movement path).
5. **Otherwise do without**: keep the current item, log once per hour `bots: <name> wants <item>, no player source yet (<reason>)`, and carry on. A bot never stalls waiting for an item.
- Ammo: buy from a vendor, or craft (Woodworking/Smithing arrows and bolts, Smithing bullets) with the existing craft code. If neither works, the bot switches to a weapon setup that needs no ammo, or fights without the ranged attack.
- Gear upgrades: the gear plan keeps choosing targets, but the bot gets each piece through 1–4. A piece it can't get is skipped for the next tier, not granted.
- The AH paths (`AH_BUY_*`) keep working as today when `AH_ENABLED` is on (test server only), but they never fall back to a grant while `PLAYER_ITEMS` is on.
- With `PLAYER_ITEMS` off, everything is exactly as before, grants included.

Also list in the notes every **non-item** grant you find (exp catch-up `CATCH_UP`, gil top-ups, skill-ups, key items, rank, teleports or warps), with `file:line`, without changing them, so the owner can decide.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `PLAYER_ITEMS = false` to `settings/bots.lua.example` with a one-line comment, and fix the comments that say restock "grants" so they say what happens with `PLAYER_ITEMS` on and off.
- Bots act only through client packets. Real players come first (vendors, gathering points, mob claims). Keep tick cost low: a want-list check at most once per bot per 5 minutes, and only when idle.
- Reuse the existing shop, craft, HELM, fishing and hunt code. No new movement or shop paths.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
- Write `JOB_GR_NOTES.md` (every grant path found, with `file:line`; what replaced each; the non-item grant list; key-off behaviour; what you couldn't confirm) and **`JOB_GR_TEST.json`** (vana-tester format, see `JOB_KA.md`): `server_log` steps showing a bot buying ammo at a vendor and a `wants … no player source yet` line, with no grant line, during 15 minutes online.
