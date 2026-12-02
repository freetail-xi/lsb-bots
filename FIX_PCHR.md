# Fix round PCHR: review findings on job PCH

PCH is committed and merged into grok/job-sync. Work in this worktree on top of it, and don't commit.

## Important

1. **Rate limiter.** The core's chat rate limiter (`PacketRateLimiter`, 200 ms per character for 0x0B5) silently drops a second chat packet, so a row could be marked 'sent' for a line nobody saw.
   - Before claiming a row, check `PChar->m_PacketRateLimits` for 0x0B5 (or whatever the core exposes; read `/home/cocien/src/server-sg/src/map`). If it's limited, leave the row queued.
   - Make sure a panel send doesn't make the next model reply get dropped either.
2. **Text encoding.** Panel text with non-ASCII, non-Japanese characters reaches the client as mojibake.
   - Always run panel text through `utf8ToShiftJis`. ASCII comes through unchanged.
   - In `cleanText`, drop or replace code points that Shift-JIS can't hold (emoji, surrogates) before the claim, so `utf8ToShiftJis` can't throw.
3. **Stuck rows.** A few stuck rows at the head of the queue can block the whole outbox.
   - Give queued rows an age limit: refuse with `timed out` when `created` is older than 120 s.
   - Read past rows this map deferred, using an id cursor or a larger LIMIT.

## Nits

4. Skip bots with `leaving` set: leave the row queued, or refuse it.
5. Refuse a line starting with `#` only when `m_GMlevel > 0`.
6. Don't call `remember()` or `notePartyLine` for panel lines. Operator text must not become the bot's own memory.
7. With `lsname` empty, honour `linkshell2` / `linkshell` by slot.

## Then

Build with `build_worktree` until BUILD OK, self-review, and update JOB_PCH_NOTES.md.
