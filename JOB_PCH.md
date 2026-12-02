# Job PCH: panel chat outbox (a bot speaks a line the operator typed)

Base: `grok/job-sync` at 9395ca7. Work only in this worktree. Other dedupe jobs (D4: mission/bags/hourglass; D7: route/move/town) are running, so don't touch those files.

## Goal

The owner's web panel (a separate repo) will show every linkshell's chat, plus say/shout/yell. It reads LSB's `audit_chat` table. The owner wants to **answer back from the panel**.

The panel can't speak as a real player. Instead, **a bot the operator picks speaks the line**, through the same client chat packet a bot already uses. Bots act only through client packets.

## Build (behind a new setting `PANEL_CHAT`, default false, read with `settingOr`)

1. **A table `bot_panel_say`.** Add it to the module's SQL the way the other bot tables are created. Find where `bot_pool` and its friends are created, and follow that pattern; make it re-run safe.
   - Columns:
     - `id` (auto increment);
     - `created` (timestamp);
     - `speaker` (char name);
     - `channel` (`say`, `shout`, `yell`, `linkshell`, `linkshell2`, `party`);
     - `lsname` (nullable: for linkshell, which shell);
     - `text` (varchar 255);
     - `status` (`queued` / `sent` / `refused`);
     - `reason` (nullable);
     - `handled` (timestamp, nullable).
2. **Poll it.** Every ~2 s while `PANEL_CHAT` is on, read up to 5 `queued` rows, oldest first. Keep it cheap: one indexed SELECT per poll, and nothing while the setting is off.
3. **For each row:**
   - **Find the speaker.** It must be an online pool bot (`isPoolChar`). Never a real player. If it isn't, mark the row `refused` with the reason `not an online bot`.
   - **Linkshell:** the bot must wear that shell (`lsname` matching the linkshell name in slot 1 or 2). Send on the slot it's in. Otherwise refuse with `not wearing <ls>`.
   - **Party:** the bot must be in a party.
   - **Say, shout, yell:** allowed anywhere the game allows them. Yell follows the zone's yell rules; refuse if the zone forbids it.
   - **Send** through the existing bot chat send path (the same function the bot's model replies use: find it in `bot_chat.cpp`, e.g. what `deliverChat` uses). Don't write a new packet path.
   - **Text:** clip it to the game's length limit, and strip control characters.
   - **Mark the row** `sent` or `refused`, with `handled = NOW()`.
   - **Log** one line per row: `bots: panel line for NAME (channel) sent|refused: reason`.
4. **Audit:** the existing audit_chat logging in the core then records the line like any other chat. Don't add your own audit.
5. **Docs:** document the setting in `settings/bots.lua.example`, with a short comment that says it's for the operator panel and is test server only.

## Rules

- Read `/home/cocien/src/grok-queue/cursor-rules/grok-house.mdc` and follow it.
- Real players come first. Never speak as a real player, and no grants.
- Don't edit `settings/bots.lua`, the server sources, or core LSB.
- Compile with `build_worktree` until BUILD OK. Self-review twice (/review-bugbot and bot-reviewer), fix, and build again.

## Deliverables

- The code.
- `JOB_PCH_NOTES.md`, including:
  - the exact table schema;
  - the panel's INSERT example;
  - the log lines;
  - what you couldn't verify;
  - a "Self-review" section.
