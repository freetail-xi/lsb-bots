# JOB_JP2 notes

Fixes from the M1RV live test (Ddd telling Akichi, 2026-11-27 00:01–00:03). All of it is behind `JP_BOTS`. `settings/bots.lua` was not touched. Nothing was compiled here.

Ddd is level 99. The JP bots are 75. `PARTY_LEVEL_SPREAD` is 3, so the old invite path refused every JP leader before it looked at party size. Akichi's party was already full (6). Tomoho's party had room (3) and was never asked. There was no log either way. Akichi still answered, and the model line `じあじょくつ` went out because it contained kana.

## Settings

`settings/bots.lua.example` line 136, next to `JP_ONLY_MINUTES`:

- `JP_LLM_MODEL = ''`

Read with `settingOr` in `bots.h` lines 159-163 (`jpLlmModel`). A missing key is `''`. `''` means `LLM_MODEL`, and the chat request is built the same way as before, including omitting `model` when `LLM_MODEL` is empty (`bot_chat.cpp` lines 1245-1255). A non-empty name is sent only for a JP bot while `JP_BOTS` is on. Party orders (`bot_brain.cpp`) stay on `LLM_MODEL`.

## Logging

- `bots: jp <player> asked to join (<bot>)` when a real player's Japanese join line marks them JP-ok (`bot_chat.cpp` line 1661). The name in parentheses is the JP bot they told, or the one the line names.
- `bots: jp invite <player> by <leader>` when that leader's invite packet goes out (`bot_ai.cpp` line 7572).
- `bots: jp no invite for <player>: <reason>` when it does not. Current reasons are in the JP3 section. `party filled` is not logged anymore.

The invite packet is the leader's next think after the tell. `handleChat` runs after `think` in the same tick.

## Who invites

`queueJpInvite` (`bot_chat.cpp` lines 2136-2209). The JP3 section is the current rule. Short form:

1. The asked bot's own party, when `jpOpenSlots` is positive (`bot_chat.cpp` line 2160, `skipEvent` true). A solo bot has 5 slots. A member's party invites through that party's JP leader. Zoning does not count. The asked party may be in an event zone.
2. Otherwise the JP leader on this map process with the most free slots, any zone, not zoning, not in an event zone (`jpOpenSlots`, `bot_ai.cpp` lines 6673-6701). A solo leader's 5 slots beat a party with fewer free slots. Log `bots: jp <player> handed to <leader>` (line 2184).
3. If nobody has a slot, the asked leader queues a make-room invite (line 2191) and the next think kicks, then a later think invites. See JP3.

The player is put at the front of that leader's invite list. A second ask moves them onto the new leader and off the previous one.

Make-room is AL's rule. `spareBot` (`bot_ai.cpp` lines 5320-5347) is the lowest-level pool character who is not the leader. A tie takes the later member, who joined last. A real player is never chosen. The kick is `kickFromParty` (`bot_ai.cpp` lines 5302-5317), the same `0x071` Kind Party. It is not sent on the same tick as the invite. The log is still `bots: <leader> makes room for <player>`.

`PARTY_LEVEL_SPREAD` is not applied to this invite. Ddd at 99 would never enter a level-75 party, which is what the live test did. Other invites, including bot-to-bot, still use the band (`bot_ai.cpp` lines 7580-7587). The invite packet is the usual `0x06E`. Another zone sends `ActIndex` 0, the same as every other cross-zone invite.

A player who is already in a party is not invited. The asked bot's reply is ordinary chat in that case, not the "party is full" line.

The asked bot's reply tells the model which of the two outcomes it is (`bot_chat.cpp` lines 1311-1329). Situation 1: an invite is queued (own party, a handoff, or a make-room that will invite after the kick). Situation 2: nowhere to put them. That note is on the request, so the fallback below can tell them apart. A line that says the other outcome is replaced before it is sent (JP3).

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

Cohort 2 stays offline, same as JP. `request.japanese` is false, so the quality check, the retry, and the fallback do not run. `jpLlmModel` is not read. The invite branch in `think` reduces to the old condition: no party, or leader of a party that is not full (`bot_ai.cpp` lines 7496-7498, the `jpBotsOn()` terms are false). The full-party handoff and the make-room wait are inside that `jpBotsOn()` check, so they do not run. No `bots: jp` lines. Keystone and the pool are unchanged.

## What was not confirmed

This tree was not compiled. The live test already showed the outgoing bytes: the client displayed `じあじょくつ` exactly, so Shift-JIS from `say()` is what the client decodes. Incoming 「入れてください」 reached Akichi and got a reply, so that tell was accepted as Japanese. How vana-client encodes typed Japanese is still the assumption from JOB_JP: Shift-JIS on the C2S packet.

## JP3 fix

Live test, 2026-11-27 08:15, Ddd telling Akichi. Akichi's JP party was full. Tomoho's JP party had room. The log was `asked to join (Akichi)`, then `no invite for Ddd: party filled`, then the fallback `了解です、招待しますね`. No invite within 60s. The think branch that logged `party filled` cleared the queued name. That line is gone. A full party is not a drop.

`queueJpInvite` (`bot_chat.cpp` 2136-2209) runs when the tell is handled:

1. Own party first when `jpOpenSlots(*askedLeader, true) > 0` (line 2160). `jpOpenSlots` (`bot_ai.cpp` 6673-6701) returns -1 when the bot is not a JP bot, has no entity, is zoning (`charZoning`), is not the leader, or the party already has 6. A solo leader returns 5. Otherwise the free slots are `6 - max(members.size(), LoadPartySize())`. `skipEvent` true means the asked party can still invite from Sky, Sea, or Dynamis.
2. Else the other online JP bot with the strictly largest `jpOpenSlots` (event zones excluded, zoning excluded). `queueOn` puts the player at the front of that leader's list and takes them off any other leader. Log `bots: jp <player> handed to <leader>` (line 2184). Returns an invite, so the reply is situation 1.
3. Else, if the asked leader is here, not zoning, and `hasSpareBot` (`bot_chat.cpp` 2066), queue on that leader with make-room set (line 2191). Still situation 1: the invite is queued, and it goes out after the kick. The reply may say 「招待しますね」.
4. Else log `bots: jp no invite for <player>: <reason>` (line 2208) and return full. Reasons here: `every jp party is full`, `leader not here`, `leader is zoning`, `no bot to drop`. Plus `already in a party` (line 2140) before any of this, which returns neither invite nor full, so the reply stays ordinary chat.

`think` (`bot_ai.cpp` 7496-7603) sends the packet. The condition is the old one, plus a full JP party that still has this name queued. When that party is full and the name is a JP invite:

- Leader zoning: erase, `jpClearInvite`, log `bots: jp no invite for <player>: leader is zoning` (line 7513).
- A kick is already waiting (`jpRoomWaiting`, `bot_chat.cpp` 2870): if 10s have passed, erase and log `bots: jp no invite for <player>: room did not open` (line 7521). Otherwise leave the name at the front. No second kick, and no invite on this tick.
- No kick pending, and `passJpInvite` (`bot_chat.cpp` 2886-2911) finds a leader with more than zero free slots: the name moves, and the log is `bots: jp <player> handed to <leader>` again (line 2909). This is the race the 08:15 log hit: queued on a leader who was full by the next think.
- Else `spareBot` + `kickFromParty`, `jpHoldRoom` (line 2864, starts the 10s clock), logs `bots: <leader> makes room for <player>` and `bots: jp <player> waits for a slot (<leader>)` (lines 7532-7533). `hold` stays true, so this tick does not send `0x06E`.
- No spare bot: erase, log `bots: jp no invite for <player>: no bot to drop` (line 7539).

The next think where the party is not full (`!IsFull()` and fewer than 6 members) takes the normal send path and logs `bots: jp invite <player> by <leader>` (line 7572). That is the think after the kick has landed. `IsFull()` is still respected, so a stale `LoadPartySize()` of 6 does not produce an invite the server would reject. Other send-tick reasons, unchanged: `not jp-ok` (7576), `already in a party` (7595), `not online` (7599).

Real players stay first: `spareBot` never returns one. `PARTY_LEVEL_SPREAD` is still skipped only for the Japanese real-player ask (`jpQueued`, line 7567). `JP_BOTS` off never enters the full-party block.

The reply is situation 1 only when `plan.invite` is true (`bot_chat.cpp` 1663-1669), which is own party, a handoff, or a queued make-room. Situation 2 is the no-invite return. After the model line is accepted, a situation 1 line that contains いっぱい is replaced with 「了解です、招待しますね」, and a situation 2 line that contains 招待 is replaced with 「今PTいっぱいです、ごめんなさい」 (`bot_chat.cpp` 876-885). The quality fallback (`jpFallback`, lines 761-771) is unchanged.

`JOB_JP2_TEST.json` still waits for a party invite from any sender and for `bots: jp invite Ddd by`. It also waits for `bots: jp Ddd handed to`, which is the full-party path this test sets up (Akichi full, some other JP leader with a slot). It does not require the leader's name.

## Bad position on zone-out

Same morning, MISSIONS off, KEY_BOTS / JP_BOTS / ALLIANCE / KEY_ALLIANCE on:

```
pull by Monagnaud ended: back at camp
Query Failed: UPDATE chars SET pos_zone… pos_y … Out of range value for column 'pos_y'
CZone:: Port_Windurst DecreaseZoneCounter <0> Gobbagibbi
```

`chars.pos_y` is `float(7,3)` (`server-ref/sql/chars.sql` line 17), so NaN, inf, and any |y| above 9999.999 fail that UPDATE. `SendToZone` (`server-ref/src/map/utils/charutils.cpp` lines 6875-6888) writes `loc.p` on the zone-out. That is the statement in the log. DecreaseZoneCounter is the zone then dropping Gobbagibbi.

The height is not a camp row or a zone line. `DetourNavMesh::moveAlongSurface` (`server-ref/src/map/navmesh/detour_navmesh.cpp` lines 542-574) calls `getPolyHeight` on the last visited poly and stores that height with no status check (line 570). A degenerate off-mesh link leaves that height non-finite, and a bad poly can come back far outside the zone. `findClosestValidPoint` and `findRandomPosition` can do the same. `stepTowards` (`server-ref/src/map/ai/helpers/pathfind/pathfind_step.cpp` lines 71-80) copies `target.y` onto the character when the step arrives. The next `travel()` or handoff then saves that y. The server navmesh is read-only, so the fix is on the bot side, before the point is written.

What was applying those points, and what it does now:

- `stepSafely` (`bot_ai.cpp` 583-617) refuses a bad `moveAlongSurface` result, a bad closest-point unstuck warp, and a bad straight-line target. Sources `navmesh` and `unstuck`. It does not step.
- `pathNear` (`bot_ai.cpp` 573-575) refuses a bad closest point (`navmesh`).
- `follow` (`bot_ai.cpp` 832) tags a cross-zone `travel` as `follow`. A regroup warp skips a bad leader position (`follow`, line 841) and a bad mesh snap (`unstuck`, line 850).
- `spotNear` (`bot_world.cpp` 242-258) keeps a random mesh point only when it is finite and inside range. Otherwise the anchor, or zeros if the anchor is bad. `travel` still refuses the origin.
- `snapPoint` (`bot_move.cpp` 251-263) and `ringAround` (line 381) drop a mesh point that is not finite or is out of range.
- `settle` (`bot_move.cpp` 322-346) logs source `ground` and replaces only y, from `bot.home` or else the home point. x and z stay.
- Return to camp calls `travel` with source `camp` (`bot_ai.cpp` 7893 and 7903). Other callers use the default source `travel`.

The one guard on a destination is `keepPosition` (`bot_ai.cpp` 6335-6356), called at the start of `travel` (line 6363) and at the start of `handoff` (`bot_module.cpp` 2496), before any SQL. `positionOk` (line 6315) requires all three axes finite and inside ±100000. A bad position is logged once per character per source string by `noteBadPosition` (lines 6321-6333): `bots: <name> bad position <x,y,z> from <source>`. The position, and the zone when the home point names one, become `profile.home_point`. If that home point is also unusable, `travel` does not zone and `handoff` does not write the row (`bots: could not hand <name> off (bad position)`).

`placeAt` (`bot_world.cpp` 346-353) is the login UPDATE. It has a character id and no name, so a bad or origin spot is refused with `bots: char <id> not placed in zone ...` and the row is left as it was.

±100000 is the check the job asked for. The column is tighter: a finite y between 10000 and 100000 would still fail the UPDATE. The values this path produces are NaN or far past both limits. The server tree was not changed. Nothing was compiled here.
