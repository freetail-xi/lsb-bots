# Job D2 notes

Dedupe of the JSON reader, the matching string escaper, and the pilot zone-name table. Decisions, existing log lines, packets, and the old queries are unchanged. One new read was added: `SELECT zoneid, name FROM zone_settings`, once, on the first pilot travel.

Files touched: `bot_brain.cpp`, `bot_pilot.cpp`, and additive declarations in `bots.h`. No settings, no server sources.

## Lines

`git diff --numstat` against this worktree:

| file | added | removed |
|---|---:|---:|
| bot_brain.cpp | 280 | 227 |
| bot_pilot.cpp | 59 | 612 |
| bots.h | 56 | 0 |
| **total** | **395** | **839** |

Net −444 lines. The shared parser lives in `bot_brain.cpp`, so that file does not shrink by the size of the copy that was deleted from the pilot.

## 1. JSON reader (CH.md §1, MO.md D1) — done

`Json`, `JsonMember`, and `JsonReader` are declared in `bots.h` and defined once in `bot_brain.cpp`. Both files construct `JsonReader(text, dialect)`.

The two copies were not the same parser. The differences are a `JsonDialect` argument. Each call site passes the dialect its file used before. Nothing was "fixed".

| | Pilot | Brain |
|---|---|---|
| Space before the next object key | not skipped, so `{"a":1, "b":2}` fails | skipped |
| `\uXXXX` | four characters are skipped and the value is always `?`; the hex is not checked | decoded as hex; invalid hex fails the parse; code `< 0x80` is that byte, otherwise `?` |
| `\b` and `\f` | kept as the letters `b` and `f` | dropped |
| Numbers | optional leading `-`, digits and dots, then an exponent only when a digit was seen and the exponent has digits; `strtod` must consume a character | any run of digits, `+`, `-`, `.`, `e`, `E`; `strtod` with a null end pointer, including a `0` for a token it does not accept |
| `num()` | yes | added; the brain does not call it |
| `size()` | added; the pilot does not call it | yes |
| `true` / `false` / `null` | same `compare` | same `compare` (`take()` was that compare) |
| `get` / `at` / `str` | same results | same results |

Arrays, depth 32, and the "whole text was consumed" check are the same in both old copies, so they are one path.

`JsonReader` copies its text. The old readers stored a reference to the argument, which stayed alive only because every caller used the reader in the same expression. The copy keeps those call sites valid and does not change the parse.

## 2. JSON string escapers (CH.md §1, MO.md D7) — partly done

`escape` in `bot_pilot.cpp` and `escape` in `bot_brain.cpp` produced the same bytes: `"`, `\`, and newline are escaped, and every other byte below `0x20` becomes a space. They are now `llmEscape` in `bot_brain.cpp`, declared in `bots.h`. The pilot copy reserved capacity and appended a char; the brain copy built a one-character string. Same output. The shared function reserves, like the pilot.

`jsonEscape` in `bot_chat.cpp` was left alone. It is not behaviour-neutral with the other two: it emits `\r`, `\t`, and `\u00XX` for other controls. That file is also outside this job.

## 3. Model worker threads (CH.md §1) — shared only inside the brain

The three workers were not folded into one thread. That would change behaviour:

- Chat (`bot_chat.cpp`, not editable here) drops a stale request inside the lock, retries a Japanese line, parses with `jsonString`, throttles its warning, and reads `LLM_TIMEOUT` with `settings::get`.
- The pilot reads `LLM_TIMEOUT` with `settingOr(..., 30)`, does one round, records `usage` tokens, and swallows errors with no log line.
- The brain reads `LLM_TIMEOUT` with `settings::get` (then clamps to 5), does up to three rounds against one deadline, and logs `ShowWarningFmt` / `ShowErrorFmt` lines that the pilot does not.

One thread would also serialise those calls. They stay three threads.

`askBrain` and `askHuntReply` already share one brain worker (`ensureWorker`, one `once_flag`). The audit's "two worker threads" (`bot_brain.cpp` around the old 1432/1492) is already fixed in this tree. What was still copied was the request text: the `"model":` prefix, the head/tail format, `nextId`, `contexts`, and the enqueue. Those are now `modelPrefix`, `brainParts`, and `enqueue`. The blank-line check, `ensureWorker`, and each call's own system text and tools stay at the call site. `LLM_THINK_TOKENS` is still `settings::get` there, and the pilot's `settingOr` / base of 200 is untouched. The strings pushed on the queue are the same.

## 4. Zone-name table (CH.md §4) — done

`kZoneNames` (300 entries, ids 0–299) was compared with `zone_settings.name` in `server-ref`, `server`, `server-sg`, and `server-grokbuild` `sql/zone_settings.sql`. Same 300 ids, no missing ids, no extra ids, zero byte differences.

The table is now one read of `SELECT zoneid, name FROM zone_settings`, stored by zone id. `findZone` still walks ids from 1, so id 0 (`unknown`) is still not a travel target, and the first matching id still wins. `kCities`, the `more` aliases, and the `rabao` check run first, unchanged.

A null result is not cached: the next travel tries again, and one warning is logged (`bots: pilot could not read zone names from zone_settings`). A successful read, including an empty one, is cached. An empty read logs `bots: pilot read no zone names from zone_settings` once. Those two lines are new and only happen when the read does not return the table. The old static table had no failure path.

## Bugs left as they were

- The pilot dialect still rejects a space between an object comma and the next key. Model replies that are pretty-printed fail in the pilot and succeed in the brain. Kept as `JsonDialect`.
- The pilot still turns every `\u` into `?` and does not check the hex. The brain still decodes ASCII `\u` and drops `\b` / `\f`.
- The brain still accepts a looser number token (`+1`, a bare `e`, `strtod` failure reported as `0`).
- Chat's stricter `jsonEscape` and the three worker loops, as above.

## Self-review

Build: `BUILD OK (lsb-bots-job-d2)`, 41 bot objects, log `/home/cocien/src/grok-logs/build-lsb-bots-job-d2.log`.

Bugbot, uncommitted diff, behaviour-equivalence pass: one finding, then removed by the findings validator. It was that a successful `zone_settings` read with zero rows sets `ready` and is never tried again. Left as written. A null result is retried. An empty result is a finished read, warned once. The installed dumps are 300 rows and match the old table, which is the path `findZone` runs.

bot-reviewer: no issues. It checked the dialect split, `llmEscape`, the `askBrain` / `askHuntReply` request text, the zone-id scan starting at 1, and that a failed read is not cached.

Checked again after those reviews: `llmEscape` output matches both old escapers, the brain enqueue still reads `LLM_MODEL` before party chat and `LLM_THINK_TOKENS` when the tail is built, and `zoneNames` is only used inside `findZone` on the tick. No further code change, so no second build.
