# Job EG2: one endgame farm party that sells in a Jeuno bazaar

You are working in the lsb-bots module (C++, LandSandBoat). The server source is read only, at `C:\Users\ryneb\src\freetail-server`. The design is `git show cocien/job-eg-design:JOB_EG_DESIGN.md`. Read it all and build its phase 2: a single farm party. The bazaar code is in `bot_shop.cpp` (Job BZ, search for `bazaar`), and the auction house code is in `bot_auction.cpp`.

## The owner's direction
A few teams of endgame bots farm things to sell in their bazaars, and they sell in Jeuno. Start with one party. This is for the test server first, behind its own switches, off by default.

## What to build
- `EG_FARM` (default false) and `EG_PARTIES` (default 1, maximum 3).
- **Forming the party:** pick 6 level-75 bots that aren't citizens and aren't in a party, with a sensible job mix (a tank, a healer, damage). Use the existing party forming and job-change code. Don't invent new party mechanics.
- **Farm targets:** a small table from the design (Halvung, Mount Zhayolm, Aydeewa, or whatever the design lists). Check each zone and mob against the server data (`data/zones/*/mobs.yaml`, plus the drops the live mob gives through `dropList()`, as Z1b does). Skip mobs with no spawn point (x and z both 0).
- **Treasure pool:** the party lots on drops with 0x041 (lot) and passes with 0x042 (pass), as a client does. Only lot on items it can sell. Ex and Rare items can't go in a bazaar, so pass on them. Pass on anything a real player in the zone could want? Keep it simple: bots never lot while a real player is in the same party or alliance.
- **Real players come first:** if a real player is fighting within 30 yalms of the party's camp, the party moves to another camp, or another zone if every camp is taken.
- **Selling:** after a set time (`EG_FARM_MINUTES`, default 90), or when bags get full, the party goes to Jeuno. Each member sits in a bazaar with its farmed goods, using the BZ code and prices. Then they rest and farm again.
- **Logs:** `bots: eg party <id> forms (...)`, `farms <mob> at <zone>`, `yields camp to <player>`, `lots <item>`, `heads to Jeuno`. Add a census line.
- **Settings:** add every key to `settings/bots.lua.example` and read each one with `settingOr`.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Keep the code style. Nothing changes while `EG_FARM` is off.
- You cannot compile here. Re-read every call against the server headers: includes, `const` correctness, types. Missing includes and `const CItem*` casts broke an earlier build.
- When done, write `JOB_EG2_NOTES.md`: the changes with line numbers, the settings, any assumptions, and a test plan for M1RV.
