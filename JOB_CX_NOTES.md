# Job CX notes

Chat only. No new setting. `bot_ai.cpp` was not edited. Party small talk is skipped while a hunt or Sage row or a call for help is active, model prompts gain one fact line while helping, and a Harem question that names a king and asks for a time of death or window is answered by `statusLine`.

## Stay back after a call for help

Fatira answered the call (`considerHelp` logs `bots: {} answers {}'s call for help on {}` at `bot_ai.cpp:14266` and does not speak), then said in /say: "Help? Stay back. Rock Lizard and Stone Eater are close."

Path: a /say is not a Sage help answer. `noteSageChat` takes say and party only for a thanks (`bot_sage.cpp:599`). "Help?" stays on `bot.heard` and reaches `respond`. Within 6 yalms of one free bot, `closeSay` (`bot_chat.cpp:2677`, range `kCloseSay` at `bot_chat.cpp:144`) sends a direct answer (`bot_chat.cpp:3190`, `optional` false). Further say is the optional reply (`bot_chat.cpp:3201`). Both call `ask` (`bot_chat.cpp:1573`), which builds the prompt with `describe` (`bot_chat.cpp:1605`). `nearbyMonsters` (`bot_chat.cpp:1118`) puts the mobs standing nearby into that prompt ("Monsters around you: Rock Lizard, Stone Eater"), and the prompt had no line saying the bot had taken the call.

Change: `helpingLine` (`bot_chat.cpp:1226`) is appended at the end of `describe` (`bot_chat.cpp:1484`). With `helpMob` set the line is "You are helping <player> with <mob>; you are fighting <mob>." The mob name is copied off the entity in that call. The caller name is copied from `zoneutils::GetChar`. `think` runs `considerHelp` before `handleChat` in the same tick, so a /say handled after the call already sees `helpMob`.

## "Not camping it" while camping the NM

While the Sage row was active and the party was on the NM, party chat got "I told you, not camping it. Bokuza tracks those spawns."

Path: two model paths. A party line the bot was already in a conversation about goes to `ask` with `optional` false (`bot_chat.cpp:3115`). Any other unaddressed party line goes to `ask` as well (`bot_chat.cpp:3119`): a `?` is a direct answer, anything else is optional. `describe` said the bot was in a party and listed nearby monsters, and it did not say which player and which NM the row was for. The model could deny the camp.

Change: the same fact line. An active row (`huntHelpRow`, `bot_hunthelp.cpp:1435`, same `helpOn` gate as `huntHelpActive` at `bot_hunthelp.cpp:1429`) produces "You are helping <player> with <what>; you are fighting <mob>; you will leave when they say thanks." The fight clause is added only when the current target is alive (`PAI` checked before `isDead`). `<what>` is the row's `nmName` with underscores turned into spaces, so a follow row stays "the quest", "the mission", "the escort", or "that". A party line with `?`, a named line, a tell, and the conversation follow-up still go out, and this line is in the prompt. `ask` adds the optional PASS instruction after `describe` (`bot_chat.cpp:1614`), so on a direct answer with no note the fact line is the last line.

A call for help can be taken while the row is still open: `considerHelp` returns early for `withPlayer` or a real player already in the party (`bot_ai.cpp:14197`), and it does not look at the row. Before the invite is accepted the bot is in neither, so both can be set. `considerHelp` runs, then `huntHelpSteer` (`bot_ai.cpp:16533`). When both are set the fact line keeps the thanks sentence and appends the call-for-help sentence (`bot_chat.cpp:1278`), so the prompt names the mob the bot walked to.

## Party rambling during the hunt

"The Dais awaits…", "Grand Palace of Hu'Xzoi…", and "Is mother still salting fish…" are party conversation starters, not answers.

Path: `chatter` (`bot_chat.cpp:3512`) calls `speakUp` (`bot_chat.cpp:1641`) on party chat when the bot is in a party with a real player (`withPlayer`, which becomes true once the Sage leads the player). Topics are at `bot_chat.cpp:3542`, including "where the party could go after this camp" and "a real-life aside: food, being tired, work or school tomorrow". Cohort voice in `describe` supplies the Harem and mother colour. `speakUp` calls `describe`, so those lines are model output. `followHelp` (`bot_hunthelp.cpp:1046`) is the same help row, so it is the same branch.

Change: at the start of that branch, after the other-zone check and before `partyQuietUntil` is touched (`bot_chat.cpp:3523`), a bot with `huntHelpActive` or `helpMob` slides only its own `nextChatter` and continues. It does not call `speakUp` and it does not move the party's quiet window. Linkshell starters are unchanged. The one-line hello on joining a party (`bot_chat.cpp:3657`) still goes out; that prompt now carries the fact line too.

Unaddressed party chat that is not a question is the other small-talk path. A helping bot skips it (`partyHelping`, `bot_chat.cpp:3114`). A line with `?` is still answered. The second listener's optional chime is skipped when that bot is helping (`bot_chat.cpp:3126`). Say, shout, linkshell, and tells are unchanged apart from the fact line.

A raise is the third fact. `raiseCallFor` (`bot_combat.cpp:3385`) is consulted only when there is no row and `helpMob` is 0. The line is "You are helping <player> with a raise." A raiser is not in a party (`bot_combat.cpp:3362` requires `PParty == nullptr` and no help row), so the party-small-talk skip does not apply to them. The name is copied in `helpingLine` and the pointer is not kept. A valid call is returned and left in the map. A call that is already stale is cleared there, which `raiseCallFor` already did on its other callers.

## "I keep no ledgers" for a king's time of death

A Harem bot asked about a king's time of death answered from the model: "I keep no ledgers of monster deaths; ask Bokuza."

Path: `hnmChat` runs only when `HNM_CAMP` is on, for a tell or a group line heard by a cohort-4 bot (`bot_chat.cpp:2246`). It returns false when the line matches none of its intents (`bot_hnm.cpp:757`), and `respond` then calls the model. The window list was "when", "window", "up yet", "is up", "pop", "popped". "tod", "time of death", and "last killed" were not on it. "window" already was.

Change: those three phrases are on the same list (`bot_hnm.cpp:755`). The match still requires a named king (`kingsNamed` / `saysPhrase`, whole words, so "tod" matches "tod?" and does not match "today"). The answer is `statusLine` (`bot_hnm.cpp:430`, returned at `bot_hnm.cpp:799`):

- "Nobody has a time of death on {name} yet."
- "{name} is up right now in {where}."
- "{name}'s window is open, we're camping {where}."
- "{name}'s window opens within the hour."
- "{name}'s window opens in about {N} hour(s)."

A line that names no king still returns false and stays ordinary chat. Reserve and notify are checked first, so "i want the" and "tell me when" keep those answers. No new canned lines beyond `statusLine`.

## What could not be verified

The client was not launched. Nothing here was watched in game. `JOB_CX_TEST.json` is the plan for the manager: a tell, "what's Fafnir's tod?", expects one of the `statusLine` strings (`HNM_CAMP` on, `vars.harem` set to an online cohort-4 bot), then a call for help beside a free Sage and a /say "Help?" that must not say stay back. Sages idle in the cities, so the rabbit half only works when a free Sage is already within 20 yalms of the mob and 6 yalms of the caller.

A /say that arrived on the tick before `considerHelp` set `helpMob` is answered from the prompt of that earlier tick, without the call-for-help sentence. The usual order is the call, then the say.

`askHuntParse` is a separate model call whose reply is a monster name or NONE. The fact line is not added there.

## Self-review

bot-reviewer on the uncommitted diff: no issues. The fact line checks `PAI` before `isDead`, copies names out of the help row, and does not keep an entity pointer. `tod`, `time of death`, and `last killed` take `statusLine` only when a king is named.

Bugbot reported two findings. Its validator dropped both. One was real and is fixed in this tree. The other stays as the job asked.

| Severity | Location | Finding | What I did |
| --- | --- | --- | --- |
| medium | `bot_chat.cpp:1234` (the first version of `helpingLine`) | A hunt row was checked before `helpMob`, so a Sage with the invite still out could take a call for help and the prompt described only the hunt. | The call-for-help sentence is built whenever `helpMob` is set and appended after the row's thanks sentence (`bot_chat.cpp:1234` and `bot_chat.cpp:1278`). Rebuilt after that edit. |
| low | `bot_hnm.cpp:755` | "last killed" plus a king's name routes a remark such as "Fafnir last killed me" to `statusLine`. | Left in place. The job names that phrase. The existing window match is a whole-word phrase, and a line with no king still falls through to ordinary chat. |

Also checked by hand:

- `std::optional` is tested with `has_value()`.
- No local named `stand`. No settings cache. No change to a real player's rows. No party leave.
- The party skip does one `huntHelpActive` lookup per bot per chatter tick and does not add a model call. `huntHelpRow` runs inside `describe`, which already runs only when a model call is being built.
- The helper does not consume `partyQuietUntil`.
- `followHelp` needs no separate skip. It is a help row.

Build: `build_worktree` on `/home/cocien/src/lsb-bots-job-cx` after the review fix. The tool client returned `MCP error -32001` (request timed out) while the compile kept going. The log `/home/cocien/src/grok-logs/build-lsb-bots-job-cx.log` has no `error:` line. `bot_chat.cpp` compiled (`[35/37]`) and the link finished (`[36/37] Linking CXX executable src/map/RelWithDebInfo/xi_map`). The binary is `/home/cocien/src/server-grokbuild/build/src/map/RelWithDebInfo/xi_map`, ELF 64-bit, 506425632 bytes, mtime 2026-12-01 07:01:43, BuildID `f8d5c5080a033c69daba2910c5a15579e5e49eb5`. The wrapper's `BUILD OK` line was not written to that log; the link itself completed and the process exited.
