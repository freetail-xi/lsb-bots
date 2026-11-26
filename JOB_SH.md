# Job SH: bots buy their supplies from NPC shops and sell loot (2026-11-26)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-sh-shopping`, on top of
every job so far (camps Y, job change JC, fishing/crafting Z2 in `bot_trade.cpp`, free-bot activities Z1, LG, CH).
Server source: `..\freetail-server` (read only).

## Why
M1RV test, 2026-11-26: free bots picked fishing 6 times and crafting 3 times, and every one failed: "has no usable
rod or bait", "needs Arrowwood Lumber to craft". Nothing gives a bot supplies, and bots cannot sell, so bags only fill.

## Find out first (read the server, don't assume)
- How NPC shops work in this LSB: the Lua side (`scripts/globals/shop.lua` or wherever `xi.shop` lives; the stock
  tables in `scripts/zones/<zone>/npcs/*.lua`, guild shops and their hours), and the packets a client sends to buy
  and sell: shop buy (c2s 0x083), sell appraise / sell confirm (0x084 / 0x085), guild buy/sell (0x0AA / 0x0AC), and
  how the server checks distance, gil and the open shop. Find the real handler files in `src/map/packets/c2s/`.
- How the module already sends a client packet as a bot (Z2 does it for fishing and synth; reuse that path).
- Where the stock lists are, so the module can know "which NPC in which zone sells item X at what price" without
  hardcoding: ideally read once at startup from the same data the server uses. If the stock only exists in Lua
  tables, say how you get it (e.g. a generated header like `tools/build_camps.py`, or calling into Lua) and pick the
  simplest that is robust.

## Do
1. **Buying.** Before a fishing or crafting trip, a bot that lacks a rod, bait, crystals or an ingredient a vendor
   sells goes to the nearest town NPC (or guild, if open) that stocks it, walks up to it (existing `travel`/walk),
   opens the shop the way a client does, and buys: a rod and 12-24 bait; crystals and ingredients for a few synths.
   It spends at most a share of its gil (setting `SHOP_GIL_SHARE`, default 30 percent) and never goes under a reserve
   (`SHOP_GIL_RESERVE`, default 1000). An ingredient nobody sells stays Z1's farm path (`wantedItem`).
2. **Selling.** When bags are nearly full (Z1 already detects it and notes "can't sell"), go to the nearest NPC vendor
   and sell items that are not equipment it uses, not crafting materials for its own craft, not rare/ex, and not
   items it is farming. Keep a short keep-list in code with a comment.
3. **Gil.** Pool bots may start with little gil. If buying is impossible, log once and fall back to today's behaviour.
   Say in the notes how much gil pool bots have and whether a starting amount is needed (suggest, don't change the
   pool data).
4. Logging: `bots: <name> buys <n> <item> from <npc> at <zone> for <gil>g`, `bots: <name> sells <n> items to <npc>
   for <gil>g`, and a reason line when a trip is skipped (no vendor, closed, no gil).
5. Settings in `settings/bots.lua.example`: `SHOPPING = true`, `SHOP_GIL_SHARE`, `SHOP_GIL_RESERVE`. Read them with
   `bots::settingOr` (bots.h) so a missing key uses the default.

## Rules
- Only edit bot_*.cpp, bots.h, settings/bots.lua.example (and a new `tools/` script plus its generated header if you
  need one; say so). Never edit `bot_camps_data.h`, `..\freetail-server`, or other folders. No git commands that
  change anything.
- Use the same packets and checks a real client goes through; never add items or gil directly.
- Don't change party behaviour, camps, job changes, or chat. Keep per-tick cost low: lookups on a pick, cached.
- Write `JOB_SH_NOTES.md`: what you found (files, packets, data), each change (file:line), a test plan for M1RV (log
  lines; how to force a bot to shop; checking gil and inventory before/after with SQL on `chars`/`char_inventory`),
  and an "Assumptions" list.
