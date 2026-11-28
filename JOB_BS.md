# Job BS: Beastmasters who solo (2026-11-27)

This worktree is `grok/job-sync` (sync8 in progress: FRESH_START cards, the GB goal planner, job unlocks, the PB party bands, EQ gear, BQ). The owner's decision:

> "About 15 bots go BST at 30 and play the solo play style."

The server repo will set 15 pool bots' card to BST (`bot_pool.card_job = 9`, card level 30–50+). Under `FRESH_START` they level a starting job to 30, unlock BST, then level BST by soloing. Today (no fresh start) the test pool already has about 16 BST bots at their pool level, and they should play the same way, so this is testable now.

## What to build (one switch: `bots.BST_SOLO`, default false, in `settings/bots.lua.example`)
1. **How a BST plays solo, like a player at that level (era: up to 75, no Treasures of Aht Urhgan+ pet features unless the server has them):**
   - **Charm.** Pick a mob in the area that is tough for the bot's level but charmable and safe (check the server: `Charm` ability script, the charm chance/duration formula and its CHR/level-difference terms, `MOBMOD`/`notCharmable` flags, NMs can't be charmed). Charm it, use it to fight easier mobs of the same area (Fight/`Sic`/Ready if available at that level), watch the charm timer and the pet's HP, `Leave` or let it go before the charm ends, and never let a freed pet kill the bot (step away, re-charm, or fight it if it's an easy one). `Reward` with pet food (bought from the vendor that sells it, like other shopping; no grants) to heal the pet.
   - **Jug pets** (`Call Beast`): the code already calls a jug pet for each fight (`bot_combat.cpp` ~2545) and plans jugs in the ammo slot (`bot_gear.cpp:387`). Under `PLAYER_ITEMS`/`FRESH_START`, jugs must be bought or made the way players do (find the vendor or craft source in the server data; no grants). Use a jug when charm is unsafe or keeps failing.
   - **Where.** Solo camps that fit a BST at its level (BSTs fight "tough"/"very tough" mobs through a pet, so their camp band is higher than a melee soloer's). Use the existing camp/solo tables (`soloPlace`, `campFitsSolo`), and add a BST band if needed. Don't crowd a zone where a party is camping.
   - **Safety.** Rest between fights per the owner's rest rule (sit at <=30% MP or low HP out of a fight, stand when full), warp/homepoint home when the bot is too weak, and don't charm mobs that link in a group around a real player.
2. **The solo play style.** A BST main (level >= 30, BST unlocked) doesn't seek or form bot parties and isn't recruited by the party builder (`formParties`/recruit `eligible`). It still accepts an invite from a real player, and then plays BST in the party (pet out, no charm of party-camp mobs unless asked). Its activity weight favours Solo strongly. It may still do its quests, missions (per mission appetite), shopping and crafting.
3. **The unlock.** BST at 30 is "Save My Son" then "Path of the Beastmaster" (Brutus in Upper Jeuno). The job-unlock runner already has rows (see `JOB_JU_NOTES.md` "Beastmaster"), but the GB planner marks pool-bot unlocks `not built yet`. Make the BST unlock run for pool bots whose card is BST (`bot_pool.card_job = 9`) when `PLAYER_JOBS`/`FRESH_START` is on: they walk to Jeuno (travel like players where the movement switches are on) and do the quests. Hook it into the goal planner's unlock goal for BST (`bot_goals.cpp`) so the goal is no longer blocked for those bots.
4. **Logs:** `bots: <name> charms <mob> (<chance>%)`, `bots: <name> charm failed on <mob>`, `bots: <name> releases <mob>`, `bots: <name> calls <jug pet>`, `bots: <name> rewards <pet> (<food>)`, `bots: <name> solos as BST at <zone>`, `bots: <name> unlocks BST`. The hourly census adds `bst soloers: <n> online, <n> with a pet`.
5. With `BST_SOLO` off nothing changes, except that the unlock is still gated on `PLAYER_JOBS` the way other unlocks are.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Cite the server scripts you followed (`/home/cocien/src/server-grokbuild`, read only) in `JOB_BS_NOTES.md`, with the log lines and how to test it alone on the test server (there are about 16 BST bots online there now). Also write `JOB_BS_TEST.json`.
