# Job D3 notes

Dedupe of the cohort linkshell copies and the chat copies named in the job. Same decisions, same log text, same scripts, same packets.

## Findings

### CH 2. Cohort linkshell copies in `bot_linkshell.cpp` — done

The four shell ids are `cohortShellIds[1..4]` (Keystone, Yamato, Famiglia, Harem). Wanderers stays `shellId`. Sage stays `sageShellId`.

One helper each, used by the old call sites in this file and in `bot_chat.cpp`:

- `offersCohort(bot, id)` — that group's switch is on, the bot's flag is set, and it is wearing the pearl
- `wearsCohortShell` — wearing that shell id (still the function `bot_module.cpp` calls)
- `cohortSecondSlot` — that pearl is in linkshell slot 2
- `cohortHasPlayers` — a real player is in the shell. `0` is Wanderers

`linkshellUpkeep` and `retryCohortPearl` loop the four groups. The per-cohort exports (`offersKeystone`, `wearsKeystone`, `keystonePlayers`, `keystoneSecondSlot`, and the Yamato, Famiglia, and Harem twins) are gone. Nothing outside these two files called them. `bot_module.cpp` only calls `wearsCohortShell`.

`cohortHasPlayers` stops at the first real member. Every caller only tested `.empty()` on the old name vector, so the boolean matches. It does not copy names.

### CH 3. `chatter()` linkshell blocks, and the cohort chain in `handleChat` — done

The five shell blocks are one loop over a `ShellTalk` table, in the old order: Wanderers, Keystone, Yamato, Famiglia, Harem. Each shell still has its own timer (`nextShell[cohort]`), still reads `CHAT_LINKSHELL_MINUTES` when that shell's gate is open, and still draws speaker, then topic, then the timer jitter.

The event-ask chain is `for (c = 1; c <= 4)` on `wearsCohortShell`, breaking at the first pearl. Keystone still wins when two pearls are worn.

The "giving a linkpearl" check is `offersPearls` or any `offersCohort`. The result is the same or.

### CH 11. Channel predicates — done for `bot_chat.cpp`

`isTell`, `isParty`, `isSay`, `isShout`, `isGroup`, and `isBroadcast` are inline in `bots.h`. `bot_chat.cpp` calls those. `isShout` is still shout only. Yell stays a broadcast.

The copies in `bot_hunthelp.cpp` (`isShoutKind` includes yell), `bot_pilot.cpp`, and `bot_sage.cpp` are outside this job's files and are still there.

### CH 12. UTF-8 decode loop — done

`nextCodepoint` is the shared step. A 4-byte sequence advances 4 and is skipped. A short or bad lead advances 1 and is skipped. `jpLineProblem` and `containsJapanese` both use it. `containsJapanese` calls `isJpLetter` for the kana and CJK ranges.

### Other CH entries that touch these files — skipped

The job names the linkshell table, the chatter copies, the cohort chain, the channel predicates, and the UTF-8 loop. Left as they are:

- `lower()` beside `lowerCase` (CH 7)
- `wantsParty` / `mentions` beside `saysPhrase`, and the where-from and no-stay lists (CH 8)
- the job-abbreviation tables in `describe` and `partyShout` (CH 9)
- `realPartyPlayer` (CH 10)
- `jpTakeRoom` (CH 16)
- `Request::optional` (CH 17)
- the repeated `GetCharByName` lookups (CH 20)
- the "real player in this zone" lambda (CH 21)
- `chattinessOf` (CH 22)
- B1 (chat worker starts only when chat is on at boot) and B4 (`respond()` uses `entity()` with no null check)

B3 in the audit says the Wanderers `addLinkpearl` skips `ensureRoom`. In this tree that call already includes `ensureRoom`, same as the cohort pearls. Left as it is.

## Lines

| File | Added | Removed |
| --- | ---: | ---: |
| `bot_linkshell.cpp` | 103 | 196 |
| `bot_chat.cpp` | 110 | 249 |
| `bots.h` | 61 | 17 |
| **Total** | **274** | **462** |

Net 188 lines removed. `bots.h` grew because the channel predicates and the shared linkshell declarations live there. The two `.cpp` files dropped 232 lines between them.

## Differences kept as parameters

Handing a pearl out, and `retryCohortPearl`, still prefer the first shell the bot is actually in, in this order: Yamato, Famiglia, Harem, Keystone (`kPearlPriority`). Anyone else still gets Wanderers. That is the old ternary, which is not cohort-id order.

Equipping, and the `addLinkpearl` script for the bot's own pearl, still walk id order: Keystone, then Yamato, then Famiglia, then the Harem. A bot flagged for two groups still runs both, in that order. Wanderers is still scripted and equipped before those four, and still calls `ensureRoom`.

`chatter()` table:

| Shell | Gate | Who may speak | Helpers | Slot | Topics | Records the speaker |
| --- | --- | --- | --- | --- | --- | --- |
| Wanderers (0) | always | `offersPearls` | skipped | always linkshell 1 | the shared 8 | yes, and the skip id passed in is 0 |
| Keystone (1) | `cohortOn` | `offersCohort` | skipped | slot 2 when that pearl is in slot 2 | the shared 8 | no; skips the Wanderers speaker |
| Yamato (2) | `cohortOn` | `offersCohort` | still speaks | slot 2 when that pearl is in slot 2 | 4 Japanese lines, Japanese prompt | no |
| Famiglia (3) | `cohortOn` | `offersCohort` | skipped | slot 2 when that pearl is in slot 2 | the shared 8 | no |
| Harem (4) | `cohortOn` | `offersCohort` | still speaks | slot 2 when that pearl is in slot 2 | 4 hunt lines, the English prompt | no |

A shell whose switch is off does not move its timer. The first tick a timer is epoch, it arms the timer and does not speak. Prompts are still the old format-string literals.

## Left unchanged on purpose

Yamato and the Harem still talk in the shell while `helpMob` or hunt help is set. The other three shells still skip those bots. Folding the inline copies into `sayInShell` without that flag would have silenced them.

`isShout` still does not treat yell as a shout. Hunt help's `isShoutKind` does, and that function stays in `bot_hunthelp.cpp`.

## Self-review

Checked the two cohort orders, the chatter random-number order (speaker, topic, then jitter), the helper-skip flag, the Wanderers slot and speaker, and the UTF-8 step lengths against the old copies before compiling.

Compile: the worktree build linked `xi_map` with no compiler errors (37 steps, including `bot_chat.cpp` and `bot_linkshell.cpp`). The tool call timed out before it could return the line; the build process then exited on its own, the log has no `error:`, and the new `xi_map` is timestamped at the end of that link.

Bugbot, on the uncommitted diff, behaviour equivalence: no bugs.

bot-reviewer, same diff: no issues. It confirmed the give/retry order, the equip and chat order, `wearsCohortShell`, the chatter random draws, the helper skip, and the UTF-8 step.

Nothing from either review to change, so no second compile.
