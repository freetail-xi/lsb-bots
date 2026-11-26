# Job SC: crafters get their own materials

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Read first: `JOB_CG_NOTES.md` (craft guides), `bot_trade.cpp` (`pickSynth`, `gapOf`, `startCrafting`), `bot_shop.cpp` (NPC shopping, `shopSells`), `bot_ai.cpp` (`adjustedWeights`, the farm and gather activities, `wantedItem`, `canFarmItem`), and `bot_auction.cpp` (`matOffer`, AH buying).

## Why (from the M1RV test watch today)
In 40 minutes there were 0 crafts and 43 "needs X to craft". The most common: Chunk of Copper Ore (640), Flask of Distilled Water (4509), Piece of Arrowwood Lumber (705), Chocobo Feather (840), Wind Crystal (4098). NPC shopping covered almost none of them (7 trips, 9 buys, 48 skips). A real crafter gets materials by mining or logging, by farming mobs, by buying from NPCs or the AH, or by crafting the intermediate (lumber from logs, ingots from ore).

## What to build, behind `CRAFT_SUPPLY` (default false)
When a craft roll fails on a missing ingredient, the bot works out how to get it, in this order, and remembers the plan as its `wantedItem` (or a new field if `wantedItem` means something else):
1. **NPC**: if `shopSells` it, the existing shop trip.
2. **Intermediate**: if a `synth_recipes` row in the bot's skill makes it from things it holds or can buy (for example lumber from a log), craft that first.
3. **Gather**: if a HELM point in a zone the bot can safely reach gives it (mining for ore, logging for logs, harvesting), gather there. Use the gather data that exists (find where HELM results come from on this server: `sql/` or `scripts/`). Skip zones whose aggro mobs are more than 5 levels above the bot, as CG does.
4. **Farm**: if a mob near its level drops it (`canFarmItem`, the Z1b drop lists), farm it.
5. **AH**: only if `AH_BUY` and `AH_BUY_MATS` are on and a listing exists.
6. Otherwise give up on that recipe for 30 minutes and log it.
Crystals: bots get crystals from killing mobs in the right weather or day; if that path exists, note it; otherwise treat crystals like any other material (NPC, AH, farm).
Logs: `bots: <name> needs <item> for <recipe>: <npc|craft|gather|farm|ah|none> (<where>)`, one line per plan. A census line: plans by source, plans completed, plans given up.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while `CRAFT_SUPPLY` is off. Add it to `settings/bots.lua.example`, read with `settingOr`.
- Reuse the existing farm, gather, shop and AH paths. Don't write new movement or new packets.
- Keep the tick cheap: work out the plan once per craft failure, not every tick.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke an earlier build.
- When done, write `JOB_SC_NOTES.md`: the changes with line numbers, where each source's data comes from, the five materials above and what plan each one gets, assumptions, and a test plan for M1RV.
