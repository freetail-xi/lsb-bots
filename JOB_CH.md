# Job CH: bots answer a real player's /say when it is plainly meant for them (2026-11-25)

This folder is lsb-bots (C++ bot module for LandSandBoat, 75-era play), branch `cocien/job-ch-say-replies`. Server
source: `..\freetail-server` (read only). Chat is `bot_chat.cpp` (header comment explains the rules).

## What the owner saw (M1RV test, 2026-11-25 ~23:35, Valkurm Dunes)
The owner stood right next to a bot party (the owner was not in it). One bot levelled up and the owner said
"grats" (or similar) in /say. No bot answered, and the chat gateway got no request at all. Chat itself works: a
named line got an answer at 23:46.

Why, today: an unnamed say from a real player goes to the broadcast branch of the reply picker (`bot_chat.cpp`
~1503-1575): a citizen within 6 yalms, else up to 2 non-citizen bots get an *optional* `ask`, which first rolls
`feelsLikeTalking` (chattiness 15-85%) and then tells the model "That wasn't said to you ... reply PASS". So a
congratulation aimed at one bot usually gets nothing. Players expect a "ty!" every time.

## Do
1. **Level-ups.** Remember when each bot last gained a level (detect a rise in `GetMLevel()` in the existing per-bot
   tick or wherever the code already sees exp/levels; read the code, don't add a server hook). Keep it on the `Bot`.
2. **Congratulations.** A real player's say/shout/party/tell line that is a congratulation ("grats", "gratz",
   "grats!", "gz", "congrats", "congratulations", "nice ding", "ding" ... whole words, case-insensitive, like
   `saysPhrase`) within 60 s of a bot's level-up, from a speaker within say range of that bot (or in its party),
   is treated as addressed to that bot: a non-optional `ask`, with a note "They're congratulating you on reaching
   level N." If several bots levelled, the most recent one. Party members of that bot may still chime in
   optionally (at most one).
3. **Close-range say.** An unnamed say from a real player standing within 6 yalms of exactly one bot party (or one
   free bot), with no other real player nearer, and not `sayAddressedToOther`: one bot of that party (the nearest)
   answers non-optionally, without the "wasn't said to you / PASS" line. Further away, today's rules stay.
4. Log at debug level which rule picked the replier, so the next test can see it.

## Rules
- Only edit bot_*.cpp, bots.h in this folder. Never edit `bot_camps_data.h`, `..\freetail-server`, or other
  folders. No git commands that change anything.
- Don't change tells, party chat, linkshell, citizen rules, invites, or the bot-to-bot "no answer" rule.
- Keep the code style around your change. Only use functions/types you have read.
- Write `JOB_CH_NOTES.md`: each change (file:line), and a test plan for M1RV (stand by a party, wait for a level-up,
  /say "grats"; /say "hi" at 3 yalms from a party; /say "hi" at 15 yalms: optional as today).
