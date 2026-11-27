# Job JP: an 18-bot Japanese-only endgame group (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`. Read `JOB_KB.md` / `JOB_KB_NOTES.md` first (the Keystone key-bot group: the `key_bot` flag, the 25 generated characters, rotation, the Keystone linkshell, parties only among key bots), then `bot_chat.cpp` / `bot_brain.cpp` / `bot_orders.cpp` (how bots read tells, say and party chat, and answer through the LLM with a personality), and the invite / join-request handling (`JOB_IX`, `acceptInvite`, the join-request path).

## The owner's decision
Another group of **18 bots that do endgame**, separate from Keystone. **They speak only Japanese, and won't invite another player unless that player asks to join in Japanese. To anything else they just say "jp only" and ignore the player.** All 18 are online at once. They have their own linkshell. They party and quest **only with each other** (and real players who asked in Japanese).

## What to do, behind `JP_BOTS` (default false)
1. **The group.** Extend KB's flag into a cohort value (e.g. `key_bot` 1 = Keystone, 2 = JP, or a separate `cohort` column; pick one and keep it re-run safe), and generate `freetail/gen-jp-bots-18.py` → `freetail/new-jp-bots-18.sql`: 18 new level-75 characters with **Japanese-style romanized names** (valid FFXI names: letters only, 3-15 characters, first letter capital, checked against `freetail/new-bots-500.sql` and `freetail/new-key-bots-25.sql`), with jobs balanced for a full alliance (3 parties, each with a tank, a healer, support and damage). Add `freetail/check-jp-names.sql` (read-only, like KB's `check-key-names.sql`). Put the generator and SQL in `freetail/` (they go to the server repo, not this fork), and write the generator with paths relative to its own folder.
2. **Online.** With `JP_BOTS` on, all `JP_BOTS_ONLINE` (default 18) stay online, using KB's scheduler code with a different cohort and count. They don't take slots from the pool or from Keystone.
3. **Linkshell.** `JP_LINKSHELL` (default `'Yamato'`, letters only), worn by all 18, created and handed out like Keystone. A real player who asks for a pearl **in Japanese** gets one. Otherwise they get the "jp only" rule.
4. **Parties.** JP bots form parties and alliances only with other JP bots, plus real players who passed the Japanese ask (step 6). They never recruit or join Keystone or pool bots. They do endgame like Keystone (ALLIANCE / SKY / SEA / DYNAMIS rules apply, with "key bot only" meaning Keystone **or** JP for those checks).
5. **Japanese only, out.** Every JP bot's LLM personality and system prompt says it writes **only in Japanese** (natural, casual FFXI player Japanese), including linkshell chatter. Encode outgoing text the way the server and client expect for Japanese (check how chat bytes are encoded: FFXI uses Shift-JIS; find what `bot_chat.cpp` sends today and how vana-client and LSB handle Japanese, and cite it). If the LLM returns non-Japanese text, don't send it (retry once, or say nothing).
6. **Japanese only, in.** For any tell, /say within range or party chat to a JP bot from a **real player**:
   - Decode the message and check whether it contains Japanese (any hiragana, katakana, or CJK ideographs). **Auto-translate phrases don't count** (they're `{...}` tokens, see `bot_chat.cpp` / the autotranslate handling).
   - **Not Japanese:** reply exactly `jp only` (in the same channel, or a tell back for a tell), at most once per player per `JP_ONLY_MINUTES` (default 10), then ignore that message completely. No LLM call, no invite, no trade, no follow.
   - **Japanese:** handle it as bots handle chat today (the LLM answers in Japanese). If it asks to join (the LLM or a simple keyword check decides: 入れて, 参加, パーティ, 誘って, いいですか…), mark that player as **JP-ok for 30 minutes**. Then a JP bot leader with room sends the invite, or accepts their join request.
   - A party invite, alliance invite or join request from a real player who isn't JP-ok is **declined/ignored**, with the `jp only` reply once (rate-limited as above).
7. With `JP_BOTS` off, everything is exactly as before this job, including Keystone.

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Add `JP_BOTS = false`, `JP_BOTS_ONLINE = 18`, `JP_LINKSHELL = 'Yamato'` and `JP_ONLY_MINUTES = 10` to `settings/bots.lua.example`, with one-line comments, read with `settingOr`.
- Character creation and DB writes go through the pool's existing paths. In-game actions stay client packets.
- Real players come first everywhere else (camps, loot, claims), Japanese or not.
- Keep tick cost low: the Japanese check runs only on incoming chat, and there are no zone scans.
- Keep the code style. Reuse KB's cohort, scheduler, linkshell and party filter rather than duplicating them.
- You cannot compile here; the manager compiles after you. Re-check C++ calls against the server headers, and be exact about text encoding.
- When done, write `JOB_JP_NOTES.md`: what changed with line numbers, the 18 names with jobs, how Japanese is detected and encoded (with `file:line`), what you couldn't confirm (for example how vana-client sends Japanese input), key-off behaviour, and an M1RV test plan (an English tell gets `jp only` once and is then ignored; an English invite request is ignored; a Japanese 「入れてください」 gets an invite; linkshell chatter is Japanese; JP bots never group with Keystone or pool bots).
