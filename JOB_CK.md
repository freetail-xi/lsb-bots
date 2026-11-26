# Job CK: cooking guide, plus desynthesis and guild points awareness

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. Job CG just added craft guides: read `JOB_CG_NOTES.md`, `tools/build_craft_guides.py`, `bot_craft_guide_data.h`, and `pickSynth` in `bot_trade.cpp` first.

## Why
CG found no cooking guide by title, so cooking still uses today's pick. The wiki mirror does have them: the pages `Cooking With Kage` and `Cooking`, and the cooking table on `CatseyeXI Crafting Guide`.

## What to build
1. Extend `tools/build_craft_guides.py` so cooking gets steps from those pages, with the same rules as the other crafts (only `synth_recipes` this server has, empty `content_tag`, and a kept/dropped count). Regenerate `bot_craft_guide_data.h`. The other crafts' output must not change. Diff the header before and after, and say so in the notes.
2. Cooking ingredients are mostly NPC-sold (vegetables, meat, water). Check that `shopSells` covers the guide's ingredients, and list the ones no NPC sells.
3. **Skill-up sanity:** a guide recipe whose cap is more than 10 levels above the bot's skill can't skill it up and mostly fails. Make sure CRAFT_GUIDE never picks those. The band from the guide should already prevent this, but check it in code, since overlapping bands are kept.
4. **Selling the products:** a guide craft's results should be listable in bazaars and on the AH with the existing code (BZ and AH1). Check `bazaarOffer` is set after a guide craft, and note any product flagged Ex or Rare that can't be sold.
5. Logs as in CG. The startup line for cooking now shows real counts.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- No new setting is needed: this rides on `CRAFT_GUIDE` (off by default). Nothing changes while it is off.
- Standard library only in the Python tool; open the mirror read only (`file:...?mode=ro`, `uri=True`). The mirror is `C:\Users\ryneb\llm-cluster\lsb-llm\wiki\bgwiki.db`; page text is zlib-compressed wikitext.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types.
- When done, write `JOB_CK_NOTES.md`: the changes with line numbers, the cooking kept/dropped list, the header diff summary, the ingredient list, and a test plan for M1RV.
