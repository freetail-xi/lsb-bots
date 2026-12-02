# Job PCH notes

`PANEL_CHAT` (default false, `settingOr`) lets the operator panel queue a line. About every 2 seconds, while the setting is on, this map reads up to 16 `queued` rows (oldest `id` first, `id` greater than the page cursor) and has that online pool bot speak them through the same client chat packet `say()` already sends. The setting off means no SELECT. The table is still created at startup in `ensureSchema`, so the panel can INSERT before the setting is turned on.

A page this map leaves entirely queued is not the end of the poll. The next SELECT starts after that page's last `id`, up to 4 pages (64 rows). A row this map sends or refuses ends the walk for that poll: the rows after a deferred prefix in the same page were already visited. The next poll starts at the oldest `id` again.

`linkshell` and `linkshell2` with an `lsname` both mean "find that shell and send on the slot the bot is wearing." The channel string does not force slot 2. With `lsname` empty, `linkshell` is slot 1 and `linkshell2` is slot 2. An empty slot is `not wearing`.

## Table schema

Created with `CREATE TABLE IF NOT EXISTS` in `bot_pool.cpp` `ensureSchema`, same pattern as `bot_pool` and `bot_map_beat`:

```sql
CREATE TABLE IF NOT EXISTS bot_panel_say (
  id int(10) unsigned NOT NULL AUTO_INCREMENT,
  created timestamp NOT NULL DEFAULT CURRENT_TIMESTAMP,
  speaker varchar(15) NOT NULL,
  channel varchar(16) NOT NULL,
  lsname varchar(20) NULL,
  text varchar(255) NOT NULL,
  status varchar(16) NOT NULL DEFAULT 'queued',
  reason varchar(64) NULL,
  handled timestamp NULL DEFAULT NULL,
  PRIMARY KEY (id),
  KEY idx_panel_queued (status, id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci
```

The poll is `SELECT id, UNIX_TIMESTAMP(created) AS created_at, speaker, channel, lsname, text FROM bot_panel_say WHERE status = 'queued' AND id > ? ORDER BY id LIMIT 16`. A row is claimed with `UPDATE ... SET status = ?, reason = NULLIF(?, ''), handled = NOW() WHERE id = ? AND status = 'queued'`. Only the map whose update changes a row sends or logs it. `LIMIT 16` is the same number as `kPollRows` in `bot_panel.cpp` (the prepared-statement checker wants a literal).

## Panel INSERT

`status` defaults to `queued`. `id`, `created`, and `handled` are filled by the table.

```sql
INSERT INTO bot_panel_say (speaker, channel, text)
VALUES ('BotName', 'say', 'hello from the panel');
```

```sql
INSERT INTO bot_panel_say (speaker, channel, lsname, text)
VALUES ('BotName', 'linkshell', 'Wanderers', 'hello shell');
```

`channel` is `say`, `shout`, `yell`, `linkshell`, `linkshell2`, or `party` (case is folded). `lsname` picks the shell for either linkshell channel. Left empty, `linkshell` uses slot 1 and `linkshell2` uses slot 2. It is ignored for the other channels. `speaker` is the bot's character name.

## Log lines

One line per claimed row. The channel in the log is lowercased. The speaker is the row's speaker string.

```
bots: panel line for BotName (say) sent
bots: panel line for BotName (say) refused: not an online bot
```

On a successful send, `say()` also logs its usual `bots: NAME says (channel): text`. No extra audit row is written here. Core `audit_chat` records the packet the same way it records any other chat, when that audit is enabled.

Refuse reasons:

| reason | when |
| --- | --- |
| `not an online bot` | speaker is not an online pool bot on this map, and no other map has a live session for that pool name |
| `not wearing` | linkshell channel, empty `lsname`, and that channel's slot is empty |
| `not wearing <lsname>` | bot is not wearing that shell in slot 1 or 2 (name compared case-insensitively after decode) |
| `timed out` | `created` is more than 120 seconds before this map's `earth_time::timestamp()` |
| `leaving` | the bot's `leaving` flag is set (logout is waiting on the zone pass) |
| `not in a party` | party channel and the bot has no party |
| `yell not allowed here` | zone has no yell flag |
| `yell banned` | `[YELL]Banned` |
| `yell cooldown` | `[YELL]Cooldown` |
| `cannot here` | jail, and the channel is not say |
| `empty` | nothing left after the clip and control-character strip |
| `bad channel` | channel is not one of the six |
| `not chat` | the cleaned text starts with `!`, or with `#` while `m_GMlevel > 0` (`!` is a command for anyone; `#` is a GM broadcast only then) |
| `could not send` | the row was claimed, then the packet path returned false |

Text is clipped to 127 bytes (the chat packet keeps one byte for the NUL) on a UTF-8 character boundary. C0/C1 controls, broken UTF-8 bytes, and code points CP932 cannot hold are dropped before the row is claimed. That is a surrogate (which makes `utf8::next` throw), an emoji, and anything `encoding::UnicodeToSjis` leaves at 0. The stored `text` column is not rewritten. What remains always goes through `utf8ToShiftJis` on the wire, including an English line. ASCII is the same byte in both encodings, so an ASCII line is unchanged. An English line on a JP bot is still sent (the model-reply "must be Japanese" drop does not apply to a panel line). Quiet-down and the model shout cap do not apply. A panel line is not passed to `remember()` or `notePartyLine()`, so it does not become the bot's own memory or party history.

`PacketSystem::dispatch` drops a second `GP_CLI_COMMAND_CHAT_STD` (0x0B5) for the same character inside 200 ms, and `say()` still returns true. Before the claim, the poll reads `PChar->m_PacketRateLimits` for 0x0B5 and leaves the row queued when `lastHandled` is still inside that 200 ms. It does not call `isLimited`, because that call records the send and the real packet is then the one that gets dropped. The 200 ms matches `network.lua`'s `PACKET_RATE_LIMITS` default; the duration itself is private to `PacketRateLimiter`. A second queued line for the same bot in this poll, or a model reply already due this tick, also stays queued. After a panel send, that character's waiting non-tell replies are spaced so the first is not before the limiter stamp plus 200 ms and each later one is one logic tick (400 ms) after the previous. Two lines 200 ms apart would both be due on the next tick, and the limiter would drop the second after `deliverChat` had already taken it off the queue. Tells (0x0B6) are not moved.

A bot whose zone pointer is null is left queued and retried. A bot with `leaving` set is refused. In split mode, a name that is not on this map is left queued only when another map has a session for that pool character and that map's `bot_map_beat` is under 30 seconds old. A failed lookup also leaves the row queued. Otherwise it is refused. A queued row whose `created` time is more than 120 seconds ago is refused with `timed out`, including a row this map would otherwise have left queued.

## What I could not verify

No map was running and the game client was not launched.

- `audit_chat` actually storing the line (that depends on the server's existing chat audit flags).
- How a Japanese panel line looks in the client and in `audit_chat` after the Shift-JIS conversion.
- Yell cooldown expiry, and yell in a zone that forbids it, against a live zone.
- Split-mode timing: a map that has not written its first beat yet (the beat is written every few seconds, and only in split mode) looks offline, so a line can be refused during that startup. A session on this port for a bot not yet in the online list (mid-login) is also refused. A bot with a null zone pointer stays queued until the zone pointer returns.
- The packet rate limiter beyond reading `GP_CLI_COMMAND_CHAT_STD = 200` and the dispatch path. The poll reads `m_PacketRateLimits` and does not call `isLimited`. It was not observed on a live limiter. A server that sets that limit to something other than 200 ms will not match this check.
- Other bots can hear the line and answer, because it is a real chat packet.
- The `CREATE TABLE` was not executed against MariaDB. `created` has an explicit `DEFAULT CURRENT_TIMESTAMP`, which is the usual way to avoid the old "first TIMESTAMP column auto-updates" behaviour.

## Self-review

First compile failed. `Reply::panel` had been inserted before `stamp`, so a positional initializer passed `Request::stamp` (`uint32`) into the new `bool` and `-Werror` rejected the narrowing. `panel` is now the last field. Existing `Reply{...}` initializers still compile.

The first `leaveQueued` left a row queued forever when `owner_port` was set and there was no session (a crash leftover). That was changed to require a session. The bot-reviewer then pointed out that any session, including one whose map had stopped, still pinned the queue, and five such rows at the head of `ORDER BY id LIMIT 5` would block every later line. `leaveQueued` now requires the session's port to be a different map and `bot_map_beat.beat` to be within 30 seconds (`earth_time::timestamp()`). No pool row, a null port, a null beat, this map's own port, or a stale beat is refused as `not an online bot`.

The bot-reviewer also caught the chat rate limit. `PacketSystem::dispatch` drops a second `GP_CLI_COMMAND_CHAT_STD` for the same character inside 200 ms, and `say()` still returns true, so the row would be marked sent and the line would never be retried. Two queued lines for one bot in one poll, or a panel line in the same tick as a due model reply, hit that. The poll now sends at most one panel line per character, and leaves the row queued when `chatReplyDue` sees a reply already due for that character. The poll runs just before `deliverChat`, so that due reply is still visible. A refused row does not take the slot. An encode failure returns before dispatch, so it does not consume the limiter; that row is then marked `refused` / `could not send`.

Bugbot reported one finding. The findings validator removed it, so there was no text to apply.

Rebuilt after those fixes: `BUILD OK (lsb-bots-job-pch): 34 bot objects compiled` on `/home/cocien/src/server-grokbuild2`.

## Self-review (PCHR)

Round PCHR, on the uncommitted diff.

The rate-limit check reads `m_PacketRateLimits[0x0B5].lastHandled` and leaves the row queued when the 200 ms window is still open. `isLimited` is not called. After a send, `holdChatReplies` spaces that character's waiting non-tell lines. The first version of that function set every waiting line to the same time. `deliverChat` would then send them in one tick and the limiter would drop every line after the first, after they had already left the queue. A line that used to go out alone on a later tick was lost. They are now at least one 400 ms logic tick apart, and the first is not before the limiter stamp plus 200 ms.

Panel text always goes through `utf8ToShiftJis`. `cleanText` drops a surrogate, a non-BMP character, and any code point `UnicodeToSjis` maps to 0, before the claim, so `utf8::next` cannot throw and the client is not handed raw UTF-8. A line that is only those characters is refused as `empty`.

A queued row older than 120 seconds is refused with `timed out`. The poll reads 16 rows, and a full page that was left entirely queued is followed by the next `id`, up to 4 pages, so a few stuck rows at the head do not hide the rest. The cursor does not persist across polls: the next poll starts at the oldest id again, so a rate-limited row is retried in about 2 seconds rather than after a walk of the whole table.

A bot with `leaving` set is refused with `leaving`. A leading `#` is refused only when `m_GMlevel > 0`. A leading `!` is still always refused. An empty `lsname` uses slot 1 for `linkshell` and slot 2 for `linkshell2`. A panel line does not call `remember()` or `notePartyLine()`.

Bugbot on the uncommitted diff found no bugs. The bot-reviewer found the stacked-reply drop above; that is the spacing fix. `deliverChat` was left alone, so with `PANEL_CHAT` off a model reply is scheduled exactly as before.

Both compiles linked `xi_map` with no `error:` lines. The rebuild after the spacing fix is `BUILD OK`: 34 bot objects compiled, log `/home/cocien/src/grok-logs/build-lsb-bots-job-pch.log`, tree `/home/cocien/src/server-grokbuild`.
