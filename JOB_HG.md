# Job HG: key bots earn the Prismatic Hourglass in game (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`. Read these first:
- `JOB_KB.md` / `JOB_KB_NOTES.md`: the Keystone key bots (the `key_bot` flag, `KEY_BOTS`).
- `JOB_DY.md` / `JOB_DY_NOTES.md`: Dynamis follow, `kDynaGates`, `dynaMenu`, `approachDynamis`, and why a bot refuses the city shrouded-sand cutscene today (DY notes item 6).
- `JOB_SH.md` / `JOB_SH_NOTES.md`: how bots walk to an NPC, talk and trade through client packets.
- `JOB_ED_DESIGN.md` section 8, answer 8.

## The owner's decision
"Bots get the Prismatic Hourglass in game. They do the quests themselves (Vial of Shrouded Sand, then the purchase), with no GM or code grant." Only **key bots** do this (the Keystone group, and the JP group if `JP_BOTS` lands, so check the cohort through one helper such as `isEndgameBot`).

## Server facts to start from (verify each, cite `file:line`)
- City Trail Markings (`scripts/globals/dynamis.lua` `entryNpcOnTrigger` ~311-376, `entryNpcOnEventFinish` ~378-410): finishing the shrouded-sand cutscene gives `VIAL_OF_SHROUDED_SAND` (~384). Check the level / `Dynamis_Status` conditions for that cutscene.
- Hourglass vendors (`xi.dynamis.hourglassAndCurrencyExchangeNPCLookup` ~841, `hourglassAndCurrencyExchangeNPCOnTrade` ~925-945): Haggleblix (Beadeaux), Antiqix (Castle Oztroja) and Lootblox (Davoi). With the vial, trading exactly `PRISMATIC_HOURGLASS_COST` gil (`settings/default/main.lua` 223, default 50,000) starts `baseCs + 4`, and its event finish gives `PRISMATIC_HOURGLASS` (~1057). Confirm the event-finish option the client must send.
- The Dynamis wait between runs (`dynaWaitxDay`, `BETWEEN_2DYNA_WAIT_TIME`): read it, but don't change it.

## What to do, behind `DYNA_HOURGLASS` (default false; it also needs `KEY_BOTS` and `DYNAMIS`)
1. **Need.** A level-75 key bot without `PRISMATIC_HOURGLASS` that isn't busy (no real player in its party, not in an event zone, not mid-fight) has an hourglass errand. At most `DYNA_HOURGLASS_AT_ONCE` (default 2) bots run errands at a time across the server, so the Keystone parties aren't emptied.
2. **Vial first.** Without the vial, the bot walks to the nearest city Trail Markings in `kDynaGates` (reuse DY's table and `travel` / walk paths, **no new movement path**), talks (0x01A) and finishes the shrouded-sand cutscene with the option that gives the vial. Change DY's refusal (notes item 6) only for a bot on this errand with the key on.
3. **Gil.** The bot uses **its own gil only**. With less than `PRISMATIC_HOURGLASS_COST` (read from the server setting where a module can read it, otherwise use `DYNA_HOURGLASS_COST` default 50000 and say so), it logs once per hour `bots: <name> saving for hourglass (<have>/<cost>)` and goes on with normal play. Never grant or move gil.
4. **Buy.** With the vial and enough gil, the bot travels to one of the three goblin vendors (whichever is cheapest to reach from where it is, using the existing travel/teleport choice), trades exactly the cost in gil (the trade packet path from SH), and finishes the event. Log `bots: <name> bought a prismatic hourglass`.
5. **Fail-safe.** If any step fails (no path, NPC not found, event not started within 30 s, cutscene options unknown), log the reason once, put the bot's errand on a 6-hour cooldown and return it to normal play. A bot must never be stuck in a cutscene: if an event is open and the bot doesn't know the option, send the cancel/end option.
6. **Real players first:** don't talk to an NPC while a real player stands within 6 yalms of it (wait up to 60 s, then try later).
7. With the key off, nothing changes, including DY's refusal of the cutscene.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Every feature goes behind its own setting, default false, read with `settingOr`. Add `DYNA_HOURGLASS = false`, `DYNA_HOURGLASS_AT_ONCE = 2` (and `DYNA_HOURGLASS_COST` if needed) to `settings/bots.lua.example`, with one-line comments.
- Bots act only through **client packets** (`makePacket` + send): talk, event option, trade. No server internals that skip the client path, no key item or gil writes.
- No new movement or shop paths. Reuse DY's gates, SH's NPC/trade code and the existing travel.
- Keep tick cost low: one errand check per bot per minute at most, and no zone scans beyond finding the target NPC once per zone visit.
- **Another job (JP) is editing `bot_module.cpp`, `bot_chat.cpp` and the scheduler in parallel.** Put this job's code in a new file `src/bot_hourglass.cpp` (add it to the build the same way the other bot_*.cpp files are listed), and keep edits in other files to a few small hook calls.
- Re-check includes, const-correctness and casts against the server headers. You cannot compile here; the manager compiles after you.
- When done, write `JOB_HG_NOTES.md`: what changed with line numbers, the exact event ids and options used for the vial and the purchase (with `file:line`), what you couldn't confirm, key-off behaviour, and an M1RV test plan: (a) a key bot with 60k gil and no vial gets the vial and then the hourglass; (b) a bot with 3k gil logs "saving for hourglass" and keeps playing; (c) a real player standing at the NPC makes the bot wait; (d) with the key off, nothing changes.
