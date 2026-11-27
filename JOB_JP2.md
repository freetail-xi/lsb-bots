# Job JP2: JP bots, fixes from the first live test (2026-11-27)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`. Read `JOB_JP.md` and `JOB_JP_NOTES.md` first.

## What the live test showed (M1RV test server, 00:01–00:03)
A real player (Ddd) sent tells to Akichi, a JP bot party leader:
1. English "please invite me": Akichi replied `jp only` once. PASS.
2. A second English tell within 10 minutes: ignored. PASS.
3. 「入れてください」 (Japanese join request): **no invite came within 60 s.** Akichi's party had just filled to 6 (`yamato party Akichi: Akichi, Zeni, Hanata, Kazuno, Asue, Sayomi` at 00:01:51). Tomoho's JP party had 3 members (Tomoho, Suzuka, Asuna) but didn't invite either. There's no log line saying the player was marked JP-ok or why no invite was sent.
4. Akichi answered the Japanese tell with `じあじょくつ`, which is nonsense. The client received exactly the same text, so the encoding is right; the model's output was garbage, and the Japanese check let it through because it contains kana.

## Fix, all behind `JP_BOTS` (no change with it off)
1. **Logging:** when a real player becomes JP-ok, log `bots: jp <player> asked to join (<bot>)`. When an invite is or isn't sent, log `bots: jp invite <player> by <leader>` or `bots: jp no invite for <player>: <reason>`.
2. **Who invites:** if the asked bot's party is full, any JP party leader with room (same server, any zone) sends the invite. If every JP party is full, the asked bot's leader makes room with AL's make-room rule (drop the lowest-level, last-joined bot; never a real player), then invites. Real players come first, as everywhere else. Reply in Japanese (through the model) saying an invite is coming, or that the party is full.
3. **Reject garbage Japanese:** a model line counts as Japanese only if at least 60% of its non-space characters are kana/kanji, it's at least 4 characters long, and it isn't just repeated syllables. Also check it against a small built-in list of common FFXI chat words/particles (よろしく, お願い, です, ます, パーティ, 誘, 入, 了解, ありがとう, の, に, を, は, が, て). A line with none of them is suspicious: retry once with the instruction "write natural casual Japanese", and if the retry is still suspicious, use a fixed fallback line chosen by situation (for example 「了解です、招待しますね」 when inviting, 「今PTいっぱいです、ごめんなさい」 when full, 「よろしくお願いします」 otherwise). Log `bots: jp reply fallback (<bot>): <reason>`.
4. Add `JP_LLM_MODEL` (default `''` = `LLM_MODEL`) so JP bots' chat can be routed to a stronger model name on the router (for example `bots-quality` or `shitling`). It's read with `settingOr`; don't change the default route.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`. Add `JP_LLM_MODEL = ''` to `settings/bots.lua.example` with a one-line comment.
- Bots act only through client packets. Keep tick cost low.
- Never launch the game client.
- You cannot compile here; the manager compiles after you.
- Write `JOB_JP2_NOTES.md` (changes with line numbers, key-off behaviour) and **`JOB_JP2_TEST.json`** in the vana-tester format (see `JOB_KA.md`). Use `{bot}` for a JP bot whose party is full and `{bot2}` for a JP leader with room. Cover: an English tell gets "jp only" once; a Japanese ask to a full-party bot gets an invite from some JP leader within 60 s (`wait_event` party_invite, any sender) and the server log shows `bots: jp invite Ddd by`; the reply is judged "natural Japanese" by the model.
