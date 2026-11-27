# JOB_JP notes

Yamato, an 18-bot Japanese-only endgame group, behind `JP_BOTS` (default false). Work is only in this worktree. `settings/bots.lua` was not touched. Nothing was compiled here; the manager compiles. `python3 freetail/gen-jp-bots-18.py` was run (text only, no database). Copy `freetail/gen-jp-bots-18.py`, `freetail/new-jp-bots-18.sql`, and `freetail/check-jp-names.sql` into the server repo's `modules/bots/` the same way as the 500 and the Keystone files. They do not belong in this fork's runtime.

`key_bot` is the cohort. `0` is the pool, `1` is Keystone, `2` is JP. The column is already `tinyint`, so `2` fits, and the SQL is safe to re-run.

## Settings

`settings/bots.lua.example` lines 132-135, next to `KEY_LINKSHELL`:

- `JP_BOTS = false`
- `JP_BOTS_ONLINE = 18`
- `JP_LINKSHELL = 'Yamato'`
- `JP_ONLY_MINUTES = 10`

Read with `settingOr` in `bots.h` lines 113-129 (`jpBotsOn`, `jpBotsOnline`, `jpLinkshell`, `jpOnlyMinutes`). A missing key uses that default. The 30-minute JP-ok mark is not a setting (`bot_chat.cpp` line 2494).

## The 18 rows

`freetail/gen-jp-bots-18.py` uses seed 18 and paths next to the script (`HERE = dirname(__file__)`, line 13). It reads names from `new-bots-500.sql`, `new-key-bots-25.sql`, and `taken-names.txt` if that file is non-empty, then writes:

- `freetail/new-jp-bots-18.sql` — `CREATE` plus the `subjob` and `key_bot` `ALTER`s, then 18 inserts with `key_bot = 2`, level 75, `ON DUPLICATE KEY UPDATE name = name` (line 58). An existing row is left alone, including `charid`, `accid`, and `personality`.
- `freetail/check-jp-names.sql` — read-only `SELECT` of those 18 names in `chars` and `bot_pool`. An empty result means none of the names are already used.

No name overlaps the 500 or the Keystone 25. Jobs are 3 tanks, 3 WHM, 3 support, 9 damage, enough for three parties.

| Name | Job | Role |
| --- | --- | --- |
| Asuna | WAR 1 | tank |
| Hanata | PLD 7 | tank |
| Fumira | NIN 13 | tank |
| Hanaho | WHM 3 | healer |
| Zeni | WHM 3 | healer |
| Akichi | WHM 3 | healer |
| Reiru | RDM 5 | support |
| Natsune | BRD 10 | support |
| Rikura | COR 17 | support |
| Kazuno | THF 6 | damage |
| Suzuka | MNK 2 | damage |
| Meina | BLM 4 | damage |
| Zenji | DRK 8 | damage |
| Tomoho | BST 9 | damage |
| Asue | RNG 11 | damage |
| Sayomi | SAM 12 | damage |
| Yuuho | DRG 14 | damage |
| Sayomu | SMN 15 | damage |

## Cohort

`loadPool` reads `key_bot` into `PoolEntry.cohort` and sets `keyBot` only when the value is `1` (`bot_pool.cpp` lines 242-250). `Bot.jpBot` is cohort 2 (`bots.h` line 528). `endgameBot` (`bots.h` lines 632-635) is Keystone while `KEY_BOTS` is on, or JP while `JP_BOTS` is on.

`poolCohort` / `botCohort` (`bots.h` lines 755-778) return 0, 1, or 2. A switch that is off makes that group look like the pool. `registerJpChar` runs only when `JP_BOTS` is on (`bot_module.cpp` lines 568-574).

`flagKeyBots` still only flags cohort 0, and the SQL is `UPDATE ... SET key_bot = 1 WHERE name = ? AND key_bot = 0` (`bot_pool.cpp` lines 716-717 and 799-805). A `2` cannot become a `1`.

## Online

Still one scheduler tick (`bot_module.cpp` lines 775-800). Cohort 2 is never part of `plain` or `keyed`. `jpTarget_` is `min(JP_BOTS_ONLINE, jp rows)` and only while `JP_BOTS` is on and a real player is around (or `KEEP_ONLINE`). `drainTarget_` is the sum of the three caps. JP bots do not count toward `MAX_ONLINE` or `KEY_BOTS_ONLINE`.

`loginNext` (`bot_module.cpp` lines 1321-1324) tries `loginGroup(true)` first, then `loginGroup(false)` for Keystone, then the pool. `loginGroup` (`bot_module.cpp` lines 1223-1273) filters on `cohort == 2` or `keyBot`. The pool candidate loop skips `cohort == 2` always, and skips key rows only while `KEY_BOTS` is on (`bot_module.cpp` line 1384).

`login()` copies `jpBot` from `pool_` by char id (`bot_module.cpp` lines 2281-2284), including a handoff arrival. JP bots get no session length (`bot_module.cpp` line 2322) and `rotate` skips them (`bot_module.cpp` line 2986), so all 18 stay up. There is no spare roster. A logout (empty server, crash, over-cap) is filled by the same `loginGroup` path. An empty server still drains them with everyone else, the same as Keystone. They come back when a player is around.

`countOnline` excludes JP while `JP_BOTS` is on (`bot_module.cpp` lines 1205-1208). `countJp` is lines 1213-1219. Over-cap is per side (`classifyLogout`, lines 2686-2695). `hasUnrested` ignores cohort 2 (lines 2966-2968), so an offline JP row does not look like an unrested pool bot. Census every 10 minutes: `bots: jp bots: {}/{} online, yamato {} wearing` (line 915). Startup says the same with zeros (line 613).

## Linkshell

`ensureLinkshell` (`bot_linkshell.cpp` lines 123-147) still creates Wanderers, creates Keystone only while `KEY_BOTS` is on, and creates Yamato only while `JP_BOTS` is on. Keystone being off does not skip Yamato. Color is `0xC218` (line 33), beside Wanderers `0xF5A3` and Keystone `0x3A7E`.

`linkshellUpkeep` gives a Yamato pearl to each JP bot (lines 229 and 238-240) and equips it in slot 2 when Wanderers is already in slot 1, otherwise slot 1 (lines 296-301). Even character ids also wear Wanderers, so those wear Yamato in slot 2. A JP bot is not a key bot, so Keystone and Yamato are never both equipped by the same character.

A tell that asks for a pearl in Japanese (`パール`, `真珠`, `リンクシェル`, `リンクスシェル`, `bot_chat.cpp` lines 322-325) is queued on a JP bot (`bot_chat.cpp` lines 1933-1939). `offersYamato` wins over Keystone over Wanderers (`bot_linkshell.cpp` lines 245-248). An English ask never reaches this path: it is dropped as not Japanese, and the player hears `jp only`.

Linkshell chatter is a separate `nextYamato` timer (`bot_chat.cpp` lines 2209-2236). One wearer speaks, skipping the bot who just spoke on Wanderers. The prompt is Japanese (`今いる場所`, `一緒にやりたいこと`, `さっきあったこと`, `リンクシェルへの挨拶`) on linkshell 1, or linkshell 2 when Yamato is in slot 2.

## Parties

`sameSide` (`bot_module.cpp` lines 1545-1552) requires equal `botCohort` when either switch is on. With both off, everyone is the same side, as before. Party clusters use `botCohort` (line 1829). JP bots do not recruit strangers (`askSeekers`, line 1919). `free75` returns false for `endgameBot` (`bot_eg.cpp` lines 627-629), so a JP bot is not pulled into the endgame farm roster while `JP_BOTS` is on.

A party invite from the other cohort is declined (`bot_ai.cpp` lines 6821-6829). A party or alliance invite from a real player who is not JP-ok is declined, with one `jp only` tell (`bot_ai.cpp` lines 6831-6847). A join request from the other cohort is ignored (`bot_ai.cpp` lines 6955-6958). A join request from a real player who is not JP-ok gets one `jp only` tell and no invite (lines 6959-6965). An outgoing invite to a real player is sent only if they are JP-ok (lines 7008-7010).

Japanese that asks to join (`入れて`, `参加`, `パーティ`, `パーティー`, `誘って`, `いいですか`, `招待`, `一緒に`, `bot_chat.cpp` lines 314-319) marks that player JP-ok for 30 minutes and queues one invite (`bot_chat.cpp` lines 1421-1429, `queueJpInvite` lines 1822-1836). The inviter is a JP leader who already has room, otherwise a solo JP bot, and only if `levelNear` passes. `PARTY_LEVEL_SPREAD` still applies (default 3). A level 75 party invites a real player around 72-75. The keyword check is what decides, not a second LLM call. The hearing bot does not also invite.

`ALLIANCE`, `SKY`, `SEA`, and `DYNAMIS` "key bot only" checks stay gated on `keyBotsOn()`. JP bots pass them through `endgameBot`, so with both switches on a JP bot is not logged as `isn't a key bot` and is not turned away (`bot_ai.cpp` lines 4627, 4896, 4971, 6811; alliance packet `bot_module.cpp` line 665). Turning `JP_BOTS` on does not newly block pool bots. Those exclusions still require `KEY_BOTS`. Real players still come first for camps, loot, and claims. No new zone scans. The Japanese check runs only on incoming chat.

## Japanese out

Empty personality on a JP bot is filled with one of six "write only in Japanese" lines and saved (`bot_chat.cpp` lines 745-758). `describe()` adds a hard override, including linkshell chatter (lines 1031-1036): natural casual FFXI Japanese, never English or romaji, `PASS` to stay quiet.

The chat request is marked Japanese (`bot_chat.cpp` line 1106). The worker keeps raw UTF-8 (`jsonString` `keepUtf8`, line 672) and skips the ASCII fold in `tidy` (line 687). It retries once if the reply has no Japanese, then says nothing (lines 666 and 692-699). `PASS` / empty / `none` is silence, with no retry (lines 688-690).

`say()` drops any JP line that is not Japanese, except the exact ASCII `jp only` (`bot_chat.cpp` lines 1186-1197). The bytes copied into the client packet are `encoding::utf8ToShiftJis` (line 1192). Logs and memory stay UTF-8. A bad UTF-8 sequence is dropped rather than thrown on the map tick.

## Japanese in

Incoming chat is raw Shift-JIS. `think()` (`bot_ai.cpp` lines 6277-6294) runs `autotranslate::replaceBytes` first, then, for a JP bot only, `shiftJisToUtf8`. A real player (`GetCharByName`, not a pool character) whose text has no Japanese gets `replyJpOnly` in the same channel (a tell back for a tell) and the message is not pushed onto `heard`. No LLM, no invite, no trade, no follow. Other bots still drop non-printable bytes, unchanged (lines 6297-6305). Bot-to-bot chat is not "jp only".

`noteJpOnly` (`bot_chat.cpp` lines 2481-2489) allows one `jp only` per character id per `JP_ONLY_MINUTES`. `0` minutes means every message, because the duration compare is then false. Later JP bots in the same tick see the stamp and stay quiet.

`shiftJisToUtf8` (`bot_chat.cpp` lines 2397-2436) is the inverse of `encoding::UnicodeToSjis`. `containsJapanese` (lines 2438-2478) is true for hiragana U+3040-309F, katakana U+30A0-30FF and U+31F0-31FF, halfwidth katakana letters U+FF66-FF9D, or CJK U+4E00-9FFF and U+3400-4DBF. `{...}` from auto-translate is ASCII and does not count.

## Encoding (what the server actually does)

- FFXI chat on the wire is CP932 / Shift-JIS. `encoding::utf8ToShiftJis` is `src/common/sjis.h` line 4144. It walks UTF-8 and indexes `UnicodeToSjis[65536]` (line 44), which is the CP932 table.
- The client say packet is `GP_CLI_COMMAND_CHAT_STD` with `Str[128]` (`src/map/packets/c2s/0x0b5_chat_std.h` line 46). Tells are `GP_CLI_COMMAND_CHAT_NAME` with `Mes[128]` (`src/map/packets/c2s/0x0b6_chat_name.h` line 32). Bots send those C2S packets. `say()` copies the Shift-JIS bytes into `Str` or `Mes` (`bot_chat.cpp` lines 1214-1226).
- The server does not recode chat. `0x0b5_chat_std.cpp` takes `asStringFromUntrustedSource` of `Str` (line 120) and forwards that string into `GP_SERV_COMMAND_CHAT_STD` (line 158). `0x017_chat_std.cpp` line 45 `memcpy`s those bytes into `Mes`.
- Auto-translate is a `0xFD ... 0xFD` block, not Shift-JIS. `autotranslate::replaceBytes` (`src/map/autotranslate.cpp` line 29538) turns it into `{ English }`. That replacement runs before the Japanese check, so a phrase by itself is not Japanese.

Reply text is capped around 110 UTF-8 bytes before the conversion (`tidy` / `trimUtf8`). Shift-JIS of that text is shorter than the UTF-8, so it fits the 128-byte packet field.

## What was not confirmed

How vana-client encodes Japanese the player types. The client here is the binary at `~/.local/bin/vana-client` (and `~/.local/share/vana-client`). No source for its chat encoder turned up. LandSandBoat forwards the C2S bytes unchanged and the classic client sends Shift-JIS, which is what `shiftJisToUtf8` assumes. If vana-client sends UTF-8 instead, incoming Japanese would fail the check and the player would hear `jp only`. That has to be checked on M1RV with one Japanese tell.

This tree was not compiled.

## `JP_BOTS` off

Cohort 2 rows stay in `bot_pool` and are never logged in as pool bots (`bot_module.cpp` lines 783-786 and 1384). They do not reduce `MAX_ONLINE` as long as the remaining pool is larger than the cap. `registerJpChar` is not called, Yamato is not created (`jpShellId = 0`), there is no JP census, and the Japanese gate does not run. `key_bot = 1` rows still become ordinary bots when `KEY_BOTS` is off. `flagKeyBots` cannot turn a 2 into a 1. With both switches off, party forming, Sky, Sea, Dynamis, and the alliance rewrite match the tree before this job.

## M1RV

1. Run `freetail/check-jp-names.sql`. It must return no rows. Then have dbtool apply `freetail/new-jp-bots-18.sql`. Set `JP_BOTS = true` in the server's `settings/bots.lua`, not in this worktree. Leave `JP_BOTS_ONLINE` at 18.
2. With a real player online (or `KEEP_ONLINE`), the log shows `bots: jp bots: 18/18 online, yamato 18 wearing`. `MAX_ONLINE` and `KEY_BOTS_ONLINE` are unchanged. Even character ids wear Yamato in slot 2 if Wanderers is in slot 1. Odd ids wear it in slot 1.
3. English tell to a JP bot: one tell back, exactly `jp only`, then further English tells for 10 minutes get nothing. No invite, no follow, no trade.
4. English party invite, alliance invite, or join request from a real player who has not asked in Japanese: declined or ignored, and at most one `jp only` tell inside that window.
5. From a character within `PARTY_LEVEL_SPREAD` of 75 (default 3, so about level 72-75), say or tell `入れてください`. A JP leader with room sends the invite. That player stays JP-ok for 30 minutes, so a join request in that window is accepted.
6. Yamato linkshell lines are Japanese. An English line from the model is not sent (one retry, then silence).
7. JP bots party and alliance with each other and with that JP-ok player. They do not invite or join a Keystone bot or a pool bot.
8. With `KEY_BOTS` also on, a pool bot is still turned away from alliance / Sky / Sea / Dynamis, and a JP bot is not logged as `isn't a key bot`.
9. Set `JP_BOTS` back to false and restart. No Yamato shell, no JP census, the 18 stay offline, and Keystone plus the pool behave as they did before this job.
