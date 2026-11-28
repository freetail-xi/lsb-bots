# Job BS3: Beastmasters: charm mostly fails, no Cooking, census wrong (2026-11-28)

This worktree is `grok/job-sync` (2d27622), with Job BS (`BST_SOLO`) on the test server. The sync9 soak hour, with `BST_SOLO` on and 26 BST-main bots:
- `solos as BST` 32, `calls` 17, **`charm failed` 7 against `charms` 2**, `releases` 1, `rewards` 1. Census: `bst soloers: 12 online, 1 with a pet, 0 fishing, 0 cooking`.
- **Fishing happens** (27 lines, for example 'Miyo went fishing at Batallia Downs North Seaside, 12 casts'), but the census says 0 fishing.
- **Cooking: 0 lines.** The owner's rule is that every BST also fishes and levels Cooking.

## What to do
1. **Charm.** Compare the bot's charm target choice with the server's charm formula (`scripts/globals/job_utils/beastmaster.lua` or wherever Charm's chance is; `/home/cocien/src/server-grokbuild`, read only). Pick mobs the bot can actually charm at its level, CHR and gear (for example Even Match to Decent Challenge, not Tough), use Light Shot/Charm gear only if owned, and fall back to a jug sooner. Aim for most charm attempts to land. Log the chance it computed on each try.
2. **Cooking.** Find why no BST ever starts a Cooking synth: craft weights, the BST craft override, the recipe and supply path for Cooking (crystals and ingredients bought or fished), the guild or vendor table. Fix it so a BST with gil cooks something within its first hours.
3. **Census.** Count `fishing` and `cooking` from the bot's actual activity state at census time, and also report counts for the past hour (`fished <n>, cooked <n> in the last hour`).
4. Update `JOB_BS_NOTES.md` (a "BS3" section) and `JOB_BS_TEST.json`.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile or run it here; the manager compiles and will send you errors. The test server measures the result.
