# Job OP: an Orb Shard pilots its own bot (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`. Read these first:
- `bot_brain.cpp`: the party brain. The chat model turns a party member's line into bot actions through tool calls, every call is checked and handed to a bot that can do it, and `bot_orders.cpp` is the keyword fallback.
- `bot_http.cpp`: `httpPost`, and how replies are read off the tick thread.
- `bot_ai.cpp` `think`: what a bot does on its own (camp, follow, party, fish/craft/gather, travel, logout).
- `bot_chat.cpp`: how a bot says, tells and party-chats.
- `JOB_KB_NOTES.md` and (if present) `JOB_JP_NOTES.md`: cohorts and party filters.

## The owner's idea
"Use the bot logic with Shitling controlling a character." The three orb Shards (Feelin = M1RV, Rosia = Tylenol, **Kagkor = Shitling**) already chat through the orbs via the lsb-llm gateway. This job lets a named bot's **own decisions** come from the model too: what to do next, where to go, whom to group with. The existing bot code still carries out every action (movement, combat, party packets, fishing, crafting).

## What to do, behind `ORB_PILOT` (default false)
1. **Who.** `ORB_PILOTS` (default `''`), a comma list of bot names, e.g. `'Kagkor'`. Only those bots are piloted, and every other bot is unchanged.
2. **When.** A piloted bot asks the model for a decision every `ORB_PILOT_SECONDS` (default 60), and also right away on an event: it levels up, its party disbands, it receives a party/alliance invite, a real player sends it a tell, it dies, or its activity finishes. Only one request per pilot at a time. While a request is in flight or after a failure, the bot keeps doing whatever `think` already does.
3. **What the model sees.** A short state block (aim for under 1,200 characters): name, race, job/sub and level, HP/MP/TP, zone and the area's camp verdict (if the gateway adds one, leave room), current activity and target, party/alliance roster (bot or real player, job, level), gil, notable inventory (rods, bait, crystals, entry items), the last 6 chat lines addressed to it or its party, pending invites, and the time of day. Build it from data the bot already holds, with no zone scans.
4. **Tools (the only things the model can choose).** Reuse the party-brain tool-call format. Each tool maps onto an **existing** behaviour, with no new movement or shop paths:
   - `hunt_camp(level?)`: pick and go to a camp for its level (the existing camp choice).
   - `follow(name)`, `stay()`.
   - `party_invite(name)`, `party_accept()`, `party_decline()`, `party_leave()`; `alliance_accept()` / `alliance_decline()` (use the ALLIANCE rules when that key is on).
   - `say(text)`, `tell(name, text)`, `party_chat(text)`, `linkshell_chat(text)`. Text goes through the existing chat send path and length limits.
   - `fish()`, `craft(skill?)`, `gather()`: the existing free-time activities.
   - `travel(zone or city)`: the existing travel / teleport path.
   - `rest()`, `log_out()` (paced, like the existing logout).
   - `keep_going()`: no change.
   
   Validate every call as `bot_brain.cpp` does. If the bot can't do it (wrong zone, no rod, party full, level range), don't act; log `bots: pilot <name>: <tool> refused (<reason>)` and include that reason in the next request's state.
5. **Model and route.** Use the existing `LLM_URL` / `LLM_API_KEY` / `LLM_MODEL` and gateway. Add `ORB_PILOT_MODEL` (default `''` = `LLM_MODEL`) so a pilot can be routed to the Shitling orb's model name if the gateway supports it. Put the bot's name in the request so the gateway can attach its soul and journal as it does for chat. Respect `LLM_TIMEOUT` and `LLM_THINK_TOKENS`.
6. **Guards.** Real players come first everywhere (camps, claims, loot, alliance spots). A pilot never trades gil or items to anyone unless an existing trade path already allows it. A pilot can't get the bot into a state the bot AI can't leave: if the bot hasn't moved or changed activity for 10 minutes after a pilot decision, drop the decision and let `think` take over for 10 minutes. Cap pilot calls at `ORB_PILOT_MAX_PER_HOUR` (default 90) per bot.
7. **Log.** One line per decision: `bots: pilot <name>: <tool>(<args>) — <the model's one-line reason>` (truncate to 160 characters), so the owner can watch the orb play in the server log.
8. With `ORB_PILOT` off, or for any bot not in `ORB_PILOTS`, everything is exactly as before.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `ORB_PILOT = false`, `ORB_PILOTS = ''`, `ORB_PILOT_SECONDS = 60`, `ORB_PILOT_MODEL = ''` and `ORB_PILOT_MAX_PER_HOUR = 90` to `settings/bots.lua.example`, with one-line comments, read with `settingOr`.
- Bots act only through **client packets** (`makePacket` + send), via the functions that already do this.
- Real players come first everywhere. No new movement or shop paths.
- Keep tick cost low: HTTP stays off the tick thread (as in `bot_brain.cpp`), and the state block is built only when a request is sent.
- Put the new code in a new file `bot_pilot.cpp` (add it to the build like the other bot_*.cpp files), with small hook calls in `think` and the event points.
- Re-check includes, const-correctness and casts against the server headers. You cannot compile here; the manager compiles after you.
- When done, write `JOB_OP_NOTES.md`: what changed with line numbers, the exact tool schema and system prompt, a sample state block, how failures fall back, key-off behaviour, and an M1RV test plan:
  (a) with `ORB_PILOTS = 'Kagkor'`, Kagkor logs a pilot decision about once a minute and acts on it;
  (b) a real player's tell to Kagkor gets a decision right away (a reply or an invite);
  (c) a refused tool is logged and the next decision differs;
  (d) with the gateway down, Kagkor keeps playing on its own;
  (e) other bots are unchanged.

## Owner's answers (2026-11-28) — these override anything above
- **Test server only.** `ORB_PILOT` defaults to false. It's turned on only on the test server.
- **A new character named for the orb:** `Kagkor` (Shitling's orb). The manager adds its pool row with a one-time test-server SQL file. You add nothing to the pool SQL. The bot module must accept a pool row named in `ORB_PILOTS` and log a clear line if that row is missing.
- **Model:** the decisions go through the existing model router that bot chat already uses (the same `LLM_URL` and settings path as the chat model; Kagkor's model is `shitling`). No new hosting or service on Shitling.
- **The tree moved on.** This worktree is the current `grok/job-sync` (sync16 and later): cohorts, the Harem, the goal planner, MOVE_* travel, the per-tick indexes. The file names and line references above are from an older tree, so find the current equivalents.
- The piloted bot still obeys every house rule: no grants, travel the player way, real players first. A model answer that asks for something illegal is ignored with one log line.

## Rules
- The house rules in `.cursor/rules/grok-house.mdc` apply. Compile with the `build_worktree` tool and run the self-review before you finish.
- Write `JOB_OP_NOTES.md` and `JOB_OP_TEST.json`.
