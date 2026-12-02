# Job PCH notes

`PANEL_CHAT` (default false, `settingOr`) lets the operator panel queue a line. About every 2 seconds, while the setting is on, this map reads up to 5 `queued` rows (oldest `id` first) and has that online pool bot speak them through the same client chat packet `say()` already sends. The setting off means no SELECT. The table is still created at startup in `ensureSchema`, so the panel can INSERT before the setting is turned on.

`linkshell` and `linkshell2` both mean "find `lsname` and send on the slot the bot is wearing." The channel string does not force slot 2.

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

The poll is `SELECT id, speaker, channel, lsname, text FROM bot_panel_say WHERE status = 'queued' ORDER BY id LIMIT 5`. A row is claimed with `UPDATE ... SET status = ?, reason = NULLIF(?, ''), handled = NOW() WHERE id = ? AND status = 'queued'`. Only the map whose update changes a row sends or logs it.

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

`channel` is `say`, `shout`, `yell`, `linkshell`, `linkshell2`, or `party` (case is folded). `lsname` is required for either linkshell channel and ignored for the others. `speaker` is the bot's character name.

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
| `not wearing` | linkshell channel with an empty `lsname` |
| `not wearing <lsname>` | bot is not wearing that shell in slot 1 or 2 (name compared case-insensitively after decode) |
| `not in a party` | party channel and the bot has no party |
| `yell not allowed here` | zone has no yell flag |
| `yell banned` | `[YELL]Banned` |
| `yell cooldown` | `[YELL]Cooldown` |
| `cannot here` | jail, and the channel is not say |
| `empty` | nothing left after the clip and control-character strip |
| `bad channel` | channel is not one of the six |
| `not chat` | the cleaned text starts with `!` or `#` (those prefixes are a command and a GM broadcast) |
| `could not send` | the row was claimed, then the packet path returned false |

Text is clipped to 127 bytes (the chat packet keeps one byte for the NUL) on a UTF-8 character boundary. C0/C1 controls and broken UTF-8 bytes are dropped. The stored `text` column is not rewritten; the wire is what gets clipped. A Japanese line, and any line from a JP bot, is converted to Shift-JIS on the wire. An English line on a JP bot is still sent (the model-reply "must be Japanese" drop does not apply to a panel line). Quiet-down and the model shout cap do not apply.

One chat packet per character per poll. A second queued line for the same bot, or a model reply already due this tick, stays `queued` for the next poll (about 2 seconds later, outside the 200 ms chat-packet limit). A bot whose zone pointer is null is left queued and retried. In split mode, a name that is not on this map is left queued only when another map has a session for that pool character and that map's `bot_map_beat` is under 30 seconds old. A failed lookup also leaves the row queued. Otherwise it is refused.

## What I could not verify

No map was running and the game client was not launched.

- `audit_chat` actually storing the line (that depends on the server's existing chat audit flags).
- How a Japanese panel line looks in the client and in `audit_chat` after the Shift-JIS conversion.
- Yell cooldown expiry, and yell in a zone that forbids it, against a live zone.
- Split-mode timing: a map that has not written its first beat yet (the beat is written every few seconds, and only in split mode) looks offline, so a line can be refused during that startup. A session on this port for a bot not yet in the online list (mid-login) is also refused. A bot with a null zone pointer stays queued until the zone pointer returns.
- The packet rate limiter beyond reading `GP_CLI_COMMAND_CHAT_STD = 200` and the dispatch path. The skip is there so a dropped packet is not marked sent. It was not observed on a live limiter.
- Other bots can hear the line and answer, because it is a real chat packet.
- The `CREATE TABLE` was not executed against MariaDB. `created` has an explicit `DEFAULT CURRENT_TIMESTAMP`, which is the usual way to avoid the old "first TIMESTAMP column auto-updates" behaviour.

## Self-review

First compile failed. `Reply::panel` had been inserted before `stamp`, so a positional initializer passed `Request::stamp` (`uint32`) into the new `bool` and `-Werror` rejected the narrowing. `panel` is now the last field. Existing `Reply{...}` initializers still compile.

The first `leaveQueued` left a row queued forever when `owner_port` was set and there was no session (a crash leftover). That was changed to require a session. The bot-reviewer then pointed out that any session, including one whose map had stopped, still pinned the queue, and five such rows at the head of `ORDER BY id LIMIT 5` would block every later line. `leaveQueued` now requires the session's port to be a different map and `bot_map_beat.beat` to be within 30 seconds (`earth_time::timestamp()`). No pool row, a null port, a null beat, this map's own port, or a stale beat is refused as `not an online bot`.

The bot-reviewer also caught the chat rate limit. `PacketSystem::dispatch` drops a second `GP_CLI_COMMAND_CHAT_STD` for the same character inside 200 ms, and `say()` still returns true, so the row would be marked sent and the line would never be retried. Two queued lines for one bot in one poll, or a panel line in the same tick as a due model reply, hit that. The poll now sends at most one panel line per character, and leaves the row queued when `chatReplyDue` sees a reply already due for that character. The poll runs just before `deliverChat`, so that due reply is still visible. A refused row does not take the slot. An encode failure returns before dispatch, so it does not consume the limiter; that row is then marked `refused` / `could not send`.

Bugbot reported one finding. The findings validator removed it, so there was no text to apply.

Rebuilt after those fixes: `BUILD OK (lsb-bots-job-pch): 34 bot objects compiled` on `/home/cocien/src/server-grokbuild2`.
