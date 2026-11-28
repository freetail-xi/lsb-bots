# Job RS: when magic users rest, the owner's rule (2026-11-27)

Module: this worktree. Server source, read only: `/home/cocien/src/server-grokbuild`.

The owner played on the test server: **magic-using bots rest after every battle once they've cast anything**, which looks wrong next to players. The rule:
- A bot sits to rest (/heal) only when its **MP is at or below 30%** (and, as now, when HP is low; keep the existing HP rule unless it's also "after every fight").
- Once resting, it **stays down until MP (and HP) are full**, then stands.
- **Healers get up early:** a bot whose role is healer (WHM, and RDM/SCH/BLU/etc. when acting as the party's healer per the party builder's roles) stands as soon as any party member's HP drops **below 50%**, and heals.
- No resting while the party is pulling or fighting a mob on the bot's party (as now), and never while a real party member is fighting in range and needs it (healer rule above).
Find the current rest logic (the "after a fight" decision, with `file:line`), replace it with this rule, and make the thresholds settings: `REST_MP_PCT = 30`, `REST_HEALER_WAKE_PCT = 50` (example file, read with `settingOr`). This is a behaviour fix with no master switch: the old "rest after casting" behaviour isn't wanted.
Log once per rest: `bots: <name> rests (mp <n>%)` and `bots: <name> stands (<full|healing <member>>)`.
Rules: work only here; don't commit; don't touch `settings/bots.lua`; client packets only; never launch the game; the manager compiles. Write `JOB_RS_NOTES.md`.
