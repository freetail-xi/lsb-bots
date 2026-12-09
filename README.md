# lsb-bots (Freetail fork)

Bot players for a [LandSandBoat](https://github.com/LandSandBoat/server) FFXI server: characters who log in,
level, form parties, quest, craft, travel and run events the way real players do, and who play alongside real
players when asked.

This is the Freetail fork of [lenonk/lsb-bots](https://github.com/lenonk/lsb-bots). The upstream module gives each bot
a real character and session that acts by sending ordinary client packets through the server's own handlers, so the
rest of the server treats it as a player. This fork builds on that to fill a 75-era world.

- **The player way.** Bots earn their items, gil, jobs and travel. They buy from vendors, farm drops, do the quests,
  walk zone lines, and ride ships and chocobos. No grants and no silent teleports.
- **Real players first.** Bots leave a player's claims, camps, spots and drops alone, never leave a player's party on
  their own, and answer when a player invites, asks, trades or calls for help.
- **Every new feature has a switch, and it's off by default.** With a switch off, the bots behave exactly as before
  that feature existed. You turn features on one at a time in `settings/bots.lua`.
- **Built to scale.** It's tested at about 1,000 bots on one map process with a 70–90 ms average tick, including a
  24-hour soak with no crashes. There's an optional split across several map processes.

## What the bots do

| Area | Highlights |
|---|---|
| Population | A pool of bots who log in and out in sessions, citizens who live in the cities, and city groups (linkshells) with their own homes and endgame |
| Parties and camps | Era camp bands, with parties gathering at Selbina and the Dunes from level 10 and in Jeuno from 18; pulls, rest, spell coordination, Call for Help. See "Parties" below |
| Combat | Job-aware fighting, healing and support; weapon skills; Beastmaster solo play with jug pets |
| Travel | Walking routes across zone lines, ships, chocobos and outpost warps, with party travel |
| Items and crafts | Vendors, bazaars, gathering (HELM), fishing and crafting following guides; small purses and real bags |
| Missions and quests | Nation missions, subjob quests, job unlocks, limit breaks, Maat |
| Endgame | Dynamis, Sky, Sea and NM hunts for the city groups; endgame farm parties |
| Fresh start | `FRESH_START` turns every bot into a new adventurer who levels the player way toward a "card" (target jobs and levels) |

The full list of features and switches is in **[BOTS_GUIDE.md](BOTS_GUIDE.md)**, the operator guide. For each switch it
gives the default, what it does, what a player notices, what it needs, and how to check that it's working.

## Parties

With `PARTY_LOCAL_FIRST` on (it ships off), bot parties form from the bots nearby and look for a healer first. They pull by con, capped by party size and healer: a short party, or one with no healer or only a low one, pulls close to its own level. They pick camps whose prey they may actually pull, move on when a camp runs dry (`PULL_CLOCK_V2`), remember deaths and wipes, skip targets that sit beside a linking or aggressive monster, and walk to far camps in stages. A party with a real player tells the player when it is keeping pulls easy, and answers questions about healers; "pull anyway" lifts the cap. `BOTS_GUIDE.md` has the rules, the party switches with their defaults, and the log lines that show a party is healthy.

## Install

1. Put this repo in the server's `modules/` directory as `bots`.
2. Add a line with `bots` to `modules/init.txt`.
3. Copy `settings/bots.lua.example` to the server's `settings/bots.lua`. It can't keep the `.lua` name inside the
   module, because the server runs every `.lua` file under a module directory as a module script. Review the values,
   in particular `MAX_ONLINE` and the chat endpoint.
4. Rebuild `xi_map`:

   ```sh
   cmake --build build --config RelWithDebInfo --target xi_map
   ```

5. Start the map and check the startup lines in BOTS_GUIDE.md, under "How to check it is working".

One-time database changes (for example the fresh-start reset) are **not** in this module, because dbtool re-runs module
SQL on every update. They live in the server repo's `freetail/db-fixes/`, and you run them by hand after a backup.

## The pool

The bots are the rows of the `bot_pool` table, which the module creates on its first start. A row with
`charid = 0` gets an account (`bot<accid>`, which can't be logged into) and a character at the next start.

```sql
INSERT INTO bot_pool (name, job, level, race, face, nation, zone, personality, chattiness)
VALUES ('Aldwin', 1, 20, 1, 2, 0, 230, 'Cheerful Hume warrior who loves a good fight.', 50);
```

## Chat

`CHAT_ENABLED`, `LLM_URL`, `LLM_API_KEY` and `LLM_MODEL` in `settings/bots.lua` choose an OpenAI-style chat endpoint
(a local llama-server works). Bots answer tells, party and linkshell chat, and answer say, shout and yell when
someone names them. With `LLM_ORDERS`, the model reads party chat for requests such as "Name pull", "camp here" or
"can someone cure me", and C++ checks every plan before a bot acts on it. Without it, keywords decide.

Gameplay doesn't depend on the model: with chat off, bots still play, party and respond to invites and orders by
keyword. `bot_pool.personality` and `bot_pool.chattiness` (0–100) shape each bot's voice.

## Commands

- `!bots`: who is online and what they're doing.
- `!bot <name>`: one bot's state and the reason for it.
- `!rotatebots [count]`: bots outside a party log out and others take their place. With no count, all of them rotate.

## Scaling notes

The bot tick runs on the map's main thread about every 400 ms, and the map watchdog ends the process if that thread
doesn't check in for 2 seconds. Single-core speed is what matters. Watch the once-a-minute `bots: tick` line. Start
with a few hundred bots and raise `MAX_ONLINE` while the average stays well under 200 ms. The "Scaling" section of
BOTS_GUIDE.md covers `QUIET_ZONES`, `PATH_BUDGET_MS`, `MAP_CAP` and the split mode.

## Repository layout

| Path | What it is |
|---|---|
| `bot_*.cpp`, `bots.h` | The module. `bot_ai.cpp` is the per-bot brain, `bot_module.cpp` the tick and population, and the rest are by topic (combat, travel, missions, trade, crafts, endgame and so on) |
| `bot_*_data.h`, `data/` | Tables: camps, shops, HELM points, craft guides, missions, job data |
| `settings/bots.lua.example` | Every switch, with its default and a one-line description |
| `BOTS_GUIDE.md` | The operator guide |
| `*_DESIGN.md`, `JOB_*.md`, `JOB_*_NOTES.md`, `JOB_*_TEST.json` | Development records: each job's spec, notes with `file:line` references, and its test. Read a job's notes to see why something works the way it does |
| `tools/` | Helper scripts |

## Credits

The upstream module is by [lenonk](https://github.com/lenonk/lsb-bots). This fork's changes are by the Freetail
operators, with much of the code written by AI coding agents and reviewed before it's merged. LandSandBoat is
GPLv3. FFXI and its client are the property of Square Enix and are not part of this repo.
