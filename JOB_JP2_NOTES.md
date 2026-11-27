# JOB_JP2 notes

Fixes from the M1RV live test (Ddd telling Akichi, 2026-11-27 00:01–00:03). All of it is behind `JP_BOTS`. `settings/bots.lua` was not touched. Nothing was compiled here.

Ddd is level 99. The JP bots are 75. `PARTY_LEVEL_SPREAD` is 3, so the old invite path refused every JP leader before it looked at party size. Akichi's party was already full (6). Tomoho's party had room (3) and was never asked. There was no log either way. Akichi still answered, and the model line `じあじょくつ` went out because it contained kana.

## Settings

`settings/bots.lua.example` line 136, next to `JP_ONLY_MINUTES`:

- `JP_LLM_MODEL = ''`

Read with `settingOr` in `bots.h` lines 159-163 (`jpLlmModel`). A missing key is `''`. `''` means `LLM_MODEL`, and the chat request is built the same way as before, including omitting `model` when `LLM_MODEL` is empty (`bot_chat.cpp` lines 1245-1255). A non-empty name is sent only for a JP bot while `JP_BOTS` is on. Party orders (`bot_brain.cpp`) stay on `LLM_MODEL`.

## Logging

- `bots: jp <player> asked to join (<bot>)` when a real player's Japanese join line marks them JP-ok (`bot_chat.cpp` line 1650). The name in parentheses is the JP bot they told, or the one the line names.
- `bots: jp invite <player> by <leader>` when that leader's invite packet goes out (`bot_ai.cpp` line 7109).
- `bots: jp no invite for <player>: <reason>` when it does not. Reasons: `already in a party` (`bot_chat.cpp` line 2141), `every jp party is full`, `leader not here`, `no bot to drop` (lines 2205-2214), and on the send tick `no bot to drop`, `not jp-ok`, `already in a party`, `not online`, `party filled` (`bot_ai.cpp` lines 7079, 7113, 7130, 7134, 7146).

The invite line is the tick after the tell. `handleChat` runs after `think` in the same tick, so the packet waits for the leader's next think.

## Who invites

`queueJpInvite` (`bot_chat.cpp` lines 2134-2216):

1. The asked bot's own party, when it has a free slot. A solo bot invites. A member's party invites through that party's JP leader.
2. If that party is full, any other JP leader on this map process who has a slot, in any zone. A party with room wins over a solo bot.
3. If every JP party is full, the asked bot's leader makes room, then invites.

The player is put at the front of that leader's invite list. A second ask moves them onto the new leader and off the previous one.

Make-room is AL's rule. `spareBot` (`bot_ai.cpp` lines 5138-5164) is the lowest-level pool character who is not the leader. A tie takes the later member, who joined last. A real player is never chosen. The kick is `kickFromParty` (`bot_ai.cpp` lines 5120-5135), the same `0x071` Kind Party, sent before the invite in that tick (`bot_ai.cpp` lines 7067-7073). The log is still `bots: <leader> makes room for <player>`.

`PARTY_LEVEL_SPREAD` is not applied to this invite. Ddd at 99 would never enter a level-75 party, which is what the live test did. Other invites, including bot-to-bot, still use the band (`bot_ai.cpp` lines 7117-7123). The invite packet is the usual `0x06E`. Another zone sends `ActIndex` 0, the same as every other cross-zone invite.

A player who is already in a party is not invited. The asked bot's reply is ordinary chat in that case, not the "party is full" line.

The asked bot's reply tells the model which of the two outcomes it is (`bot_chat.cpp` lines 1289-1316). Situation 1: an invite is coming. Situation 2: every party is full. That note is on the request, so the fallback below can tell them apart.

## Garbage Japanese

A JP model line is sent only when all of these hold (`jpLineProblem`, `bot_chat.cpp` lines 691-758):

- At least 4 non-space characters.
- At least 60% of those characters are kana or kanji (hiragana, katakana, halfwidth katakana, CJK). Equality passes.
- The kana/kanji are not one syllable, or a pair of syllables, repeated for the whole line (`repeatedSyllables`, lines 664-684).
- The line contains one of よろしく, お願い, です, ます, パーティ, 誘, 入, 了解, ありがとう, の, に, を, は, が, て.

`じあじょくつ` is long enough and all kana, and it is not a repeated syllable. It has none of those words, so it is rejected.

The first failure retries once. The retry adds a user turn, `write natural casual Japanese` (`withNaturalJapanese`, lines 774-784). `PASS`, empty, and a model miss stay silent, except a join ask (situation 1 or 2): quiet there is a failure too, because the player was told an invite is coming or that the party is full (`bot_chat.cpp` lines 831-845).

If the retry is still bad, the line is replaced and the log is `bots: jp reply fallback (<bot>): <reason>` (line 869). Reasons: `too short`, `under 60% kana`, `repeated syllables`, `no common words`, `empty`, `stayed quiet`. The replacement (`jpFallback`, lines 760-771):

- inviting: 「了解です、招待しますね」
- full: 「今PTいっぱいです、ごめんなさい」
- anything else: 「よろしくお願いします」

`jp only` is still the one ASCII line, sent without the model (`replyJpOnly`). `say()` still drops a JP line that has no kana at all, other than that exact text.

## `JP_BOTS` off

Cohort 2 stays offline, same as JP. `request.japanese` is false, so the quality check, the retry, and the fallback do not run. `jpLlmModel` is not read. The invite branch in `think` reduces to the old condition: no party, or leader of a party that is not full (`bot_ai.cpp` lines 7057-7059, the `jpBotsOn()` terms are false). No `bots: jp` lines. Keystone and the pool are unchanged.

## What was not confirmed

This tree was not compiled. The live test already showed the outgoing bytes: the client displayed `じあじょくつ` exactly, so Shift-JIS from `say()` is what the client decodes. Incoming 「入れてください」 reached Akichi and got a reply, so that tell was accepted as Japanese. How vana-client encodes typed Japanese is still the assumption from JOB_JP: Shift-JIS on the C2S packet.
