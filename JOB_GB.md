# Job GB: the goal planner (fresh start, Job B) (2026-11-27)

This worktree is `grok/job-sync` (dec0a16). It already has Job FA: the `FRESH_START` master switch and the bot card columns. Read `FS_DESIGN.md` (copied here), sections 3 and 4 "Job B", and build **Job B, the goal planner**, exactly as designed there.

## The owner's decisions (they override the design if the two differ)
- At go-live every bot (except citizens) starts at level 1 like a player. Its pool row is its **card** (for example 75DRK/37SAM), and the card is its goal: level a starting job, do the subjob quest, unlock the card's jobs, then level those jobs. The server cap is 75. There's no catch-up and no exp grant.
- All bots do missions and quests. How much they do depends on role and personality: a crafter or blacksmith personality may skip most of the nation mission line. Add a per-bot "mission appetite" derived from `play_style` and the personality/role (none, some, all), and let the planner use it.
- Parties form in the Dunes (Valkurm/Selbina) from level 10, not in starter zones. Job PB handles where; the planner only says "find a party".
- Bots travel like players where the movement switches are on. The planner never teleports a bot.
- Items come the way players get them (vendors, drops, NMs, quests). No `addItem` grants.

## What to build
- A new `bot_goals.cpp`, declared from `bots.h`, plus goal fields on the bot. It is called from `think` before the activity roll when `bots.GOALS` is on (default false, in `settings/bots.lua.example`).
- From the card, build the ordered goal list from section 3 (starting job choice, levels, subjob quest, job unlocks, limit breaks, Maat, the card's sub job). Weave in party, camp, solo, gear/scroll, bag, missions, crafting and fishing. Weight by `play_style`. Record when a goal is blocked (an hour, then fall back to the latest level goal) as designed.
- Each goal calls the code that already exists. Where a step has no code yet (subjob quest, limit breaks, some job unlocks), the goal is marked blocked with the reason `not built yet: <step>`, logged once. The planner moves on and doesn't fake it.
- `reviewJob`/`ensurePlan`: with `FRESH_START` on, the card's jobs are the plan, not random extras.
- A GM-free test aid: `bots.GOALS_LOG_BOT = "<name>"` prints that bot's full goal list and its current goal on login and when the goal changes. Log lines: `bots: <name> goal <n>/<total>: <goal>` and `bots: <name> goal blocked: <goal> (<reason>)`.
- With `GOALS` off, nothing changes.

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
- Write `JOB_GB_NOTES.md` (design choices, file:line, log lines, how to test alone) and `JOB_GB_TEST.json` (a test plan in the style of the other `*_TEST.json` files, if any exist in this tree).
