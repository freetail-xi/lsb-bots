# Job KA: key-bot-only alliances, led by the bot holding the entry item (2026-11-26)

You are working in the lsb-bots module (C++, LandSandBoat). The server source is **read only**, at `/home/cocien/src/server-ref`. Read these first: `JOB_KB_NOTES.md` (Keystone cohort, `endgameBot`, parties among key bots), `JOB_JP_NOTES.md` (cohort 2, Yamato), `JOB_AL_NOTES.md` (alliance join/leave/make-room, `lookAlliance`, `allianceTrustsClear`), `JOB_DY_NOTES.md` / `JOB_SK_NOTES.md` / `JOB_SE_NOTES.md` (event follow, entry), and `JOB_ED_DESIGN.md` section 8.

## The owner's decisions (JOB_ED_DESIGN.md section 8)
- Up to 18 bots per alliance, and a real player always gets priority for a spot (answer 1).
- **Bots may hold entry/pop items, and the bot holding the item must be the raid leader** (answer 2).
- When a real player leaves, the raid continues and a bot replaces them if possible (answer 6).
- Only Keystone bots (cohort 1) and JP bots (cohort 2) do endgame. **They never mix:** a Keystone alliance has only Keystone bots (plus real players), and a JP alliance has only JP bots (plus real players who passed the Japanese ask).

Today an alliance only forms when a real player invites bot leaders (AL). This job lets **three key-bot parties of the same cohort form an alliance by themselves**, with no real player needed.

## What to do, behind `KEY_ALLIANCE` (default false; also needs `ALLIANCE`, plus `KEY_BOTS` or `JP_BOTS` for that cohort)
1. **Who leads.** In a cohort, the alliance leader is the party leader of the party holding the run's entry item: Prismatic Hourglass (key item) for Dynamis, otherwise the bot with the relevant pop/entry item for the target (Sky/Sea items, only if those switches are on). If nobody holds one, no alliance forms (log once per hour per cohort: `bots: <cohort> alliance waits (no entry item)`). If the holder isn't a party leader, hand them the lead inside their party with the existing leader-change packet path (find it in the server: the party "leader" command / 0x077 or whatever the client sends; cite it).
2. **Forming.** Every `KEY_ALLIANCE_MINUTES` (default 5) the leader checks for full or nearly full (5+) parties of the same cohort in its zone or a city it can reach, that aren't in an alliance and have no real player. It sends alliance invites (the client packet AL already handles on the receiving side) to up to two such party leaders. Receiving leaders accept only if the inviter is the same cohort (AL's accept arm with the cohort check), and dismiss their trusts first (AL's `allianceTrustsClear`).
3. **Gathering.** Once allied, the other parties follow the alliance leader (AL's guide = main-party leader). For Dynamis, entry stays as DY does it, except that **the alliance leader may enter first when no real player is present** with `KEY_ALLIANCE` on. Every bot still needs its own hourglass to enter; a bot without one waits outside, as DY does.
4. **Real players first.** A real player's join request or alliance invite still wins: AL's make-room rules apply unchanged. If a real player joins, they don't become leader automatically; if they ask the leader for the lead in party chat ("lead", "leader") the bot hands it over.
5. **Breaking up.** The alliance dissolves (leader leaves/breaks, using AL's `leaveOrBreakUp`) when the run ends (the Dynamis status ends, the bot leaves the zone after the run) or after `KEY_ALLIANCE_IDLE_MINUTES` (default 30) with no event zone entered.
6. With `KEY_ALLIANCE` off, everything is exactly as before (AL, DY, KB and JP unchanged).

## Rules
- Work only in this worktree. Don't push or commit, and don't touch `settings/bots.lua`.
- Every feature goes behind its own setting, default false, read with `settingOr`. Add `KEY_ALLIANCE = false`, `KEY_ALLIANCE_MINUTES = 5` and `KEY_ALLIANCE_IDLE_MINUTES = 30` to `settings/bots.lua.example`, with one-line comments.
- Bots act only through **client packets** (`makePacket` + send). Reuse AL's invite/accept/leave and KB's cohort checks; don't duplicate them.
- No new movement or shop paths. Keep tick cost low: one check per cohort leader per `KEY_ALLIANCE_MINUTES`, with no zone scans beyond the bots already online.
- Another job (HG, in `bot_hourglass.cpp`) runs in parallel; put this job's code in a new file `bot_keyalliance.cpp` plus small hooks, and **use a `hasPrismaticHourglass(bot)` helper of your own** (HG may add a similar one; the manager will merge them).
- Re-check includes, const-correctness and casts against the server headers. You cannot compile here; the manager compiles after you, and will send you compiler errors to fix.
- When done, write `JOB_KA_NOTES.md` (what changed with line numbers, the leader-change packet with `file:line`, key-off behaviour, what you couldn't confirm) and **`JOB_KA_TEST.json`**, a test plan in the vana-tester format below, runnable by a real test character on M1RV.

## Test plan format (`JOB_KA_TEST.json`)
`{"name":"...","vars":{...},"steps":[...]}`. Each step is one of:
- `{"do":"run","line":"/tell {bot} hello"}`
- `{"do":"say_llm","channel":"tell|say|party","to":"Name","intent":"..."}`
- `{"do":"wait_event","type":"party_invite","match":{"from":"{bot}"},"timeout":60}`
- `{"do":"wait_chat","from":"{bot}","channel":"tell","expect":"regex","timeout":60}` (or `"judge":"plain-language condition"`)
- `{"do":"expect_no_event","type":"party_invite","for":30}`
- `{"do":"server_log","expect":"regex","timeout":120}`
- `{"do":"accept_invite"}`, `{"do":"decline_invite"}`, `{"do":"leave_party"}`, `{"do":"sleep","seconds":N}`, `{"do":"screenshot","name":"..."}`

Optional per step: `"name"`, `"on_fail":"stop"|"continue"`. The test character is a level-99 real player (Ddd) in Southern San d'Oria. Assume the manager sets the switches (`KEY_BOTS`, `ALLIANCE`, `KEY_ALLIANCE`) on the test server before the run. Cover: (a) three Keystone parties ally with no player (server log); (b) the leader is the hourglass holder; (c) Ddd requests to join the full alliance and a bot makes room; (d) a JP party never joins a Keystone alliance.
