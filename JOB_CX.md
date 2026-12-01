# Job CX: chat that contradicts what a helping bot is doing

Base: `grok/job-sync` at e433305 (the test server's sync32). Work only in this worktree.

## Background

The owner's priority is gameplay first; personalities and chat flavour are on the back burner. The one chat change allowed now is to **stop a line that contradicts what the bot is doing**.

On the test server (Nov 29), two Sages (`bot_sage.cpp`, help rows in `bot_hunthelp.cpp`) helped a real player hunt Leaping Lizzy. They did the job right, but their ordinary model chat said the opposite:

- Fatira answered the player's call for help (`considerHelp`), then said in /say: "Help? Stay back. Rock Lizard and Stone Eater are close."
- While camping the NM with the player, Fatira said in party chat: "I told you, not camping it. Bokuza tracks those spawns."
- Bokuza and Fatira filled party chat with unrelated rambling during the hunt ("The Dais awaits…", "Grand Palace of Hu'Xzoi…", "Is mother still salting fish…").
- A Harem bot asked about an NM's time of death said: "I keep no ledgers of monster deaths; ask Bokuza."

## Do

1. **Find the paths.** Find every path where a bot speaks through the model while it's helping or answering a player:
   - an HH/Sage help row (`huntHelpActive`);
   - a call-for-help answer (`helpMob`);
   - a raise call (`raiseCallFor`);
   - a follow-help (`followHelp`).
   
   They're mainly the ordinary chat in `bot_chat.cpp`: the party-chat conversation starters (`speakUp` topics), `respond`, and the "optional reply" path.
2. **No party small talk while helping.** While a bot has an active help row or `helpMob`, it doesn't start party-chat small talk.
3. **Facts in the prompt.** Answers to a direct question from the player it's helping still go out, with the current facts in the prompt: "you are helping <player> with <NM/quest>; you are fighting <mob>; you will leave when they say thanks". That way the model can't contradict them. Keep the existing prompt shape; add one short context line.
4. **Answer from the code where it knows.** When a Harem bot is asked about a king's time of death, pop or window, the answer comes from `bot_hnm.cpp` (`statusLine`), not the model. Find why "I keep no ledgers…" got through.
   - Likely cause: the line didn't match `hnmChat`'s intents and fell to the model.
   - Fix: widen the intent match for clear ToD/window questions that name a king ("tod", "time of death", "last killed", "window") and send those to `statusLine`.
   - Keep the rule that ambiguous lines go to ordinary chat.
5. **No other chat changes.** Don't change any other chat: no new personality, no new flavour, no new canned lines beyond what's needed above.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` (also in `.cursor/rules/`) and follow it.
- These are bug fixes to stop contradictions, so no new setting is expected. If you add one, it defaults to false.
- Real players come first. Bots act only through client packets. Keep tick cost low: no extra model calls.
- Don't touch `bot_ai.cpp` unless you have to (another job, PS, is working there). Prefer `bot_chat.cpp`, `bot_hnm.cpp`, `bot_hunthelp.cpp` and `bot_sage.cpp`.
- The build tree and the server sources are read only. Never edit `settings/bots.lua`.
- Compile with the `build_worktree` tool until BUILD OK, then self-review twice (/review-bugbot and the bot-reviewer subagent), fix, and build again.

## Deliverables

- The code changes.
- `JOB_CX_NOTES.md`: each contradiction above, the path it came from (file:line), what you changed, what you couldn't verify, and a "Self-review" section.
- `JOB_CX_TEST.json` in the vana-tester plan format (see `/home/cocien/src/vana-tester/JOB_VT.md` section 3). Test it like this: ask a Harem bot "what's Fafnir's tod?" and expect the `statusLine` text; call for help near a Sage and expect no "stay back" line.
