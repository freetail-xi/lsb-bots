# Job HA: the Jeuno group "Vanadiel's Harem": cohort, recruiting, NM hunts with the invite-real-players rule (2026-11-27)

Module: this worktree (with WG's cohort table, home cities and voices; read `JOB_WG_NOTES.md`). Server source, read only: `/home/cocien/src/server-grokbuild`. Design: `NM_DESIGN.md` (this folder). Build its stages for the cohort, recruiting, field NMs and HNM/King scheduling, **with the owner's answers below replacing the design's assumptions**.

## Owner answers
- **Membership:** any **female** bot whose card fits the group (a job that can hunt NMs in a party), **or whose card can be changed to fit** (the planner may rewrite the card's target jobs so she joins). **Level gate 20.** She must have reached Jeuno.
- **Size: 25** members on the roster and in the linkshell (`HAREM_SIZE = 25`); an online cap as for other cohorts (`HAREM_ONLINE`, default 18).
- Cohort `key_bot = 4`, switch `HAREM` (default false), linkshell `VanadielsHarem`, home `jeuno`, voice: a close-knit, confident all-female hunting crew who live for notorious monsters, trade rumours about spawns, and boast about claims. Keep it tasteful and original.
- **The invite rule replaces the design's strict HNM rules:** when an NM (field NM, long-respawn NM or HNM/King) is up or about to spawn (within its window), the group leader first checks for **eligible real players online**: a real character whose current main-job level suits the mob (within the design's level band for that NM). She sends each a tell asking whether they want in on the hunt (one short line from the group's voice, through the existing chat path, saying which NM, where and roughly when). A yes (a reply judged as yes by the party brain, or a party join request) gets them invited into the hunting party/alliance, with loot priority (LOOT_PASS rules). No answer within 2 minutes, or a no: **the bots hunt freely.** Rate-limit tells: one per player per NM window.
- **Long-respawn NMs count as HNMs** (e.g. Serket and other 21-hour NMs) for scheduling.
- **Era windows:** assume the server runs era HNM/King windows (21–24 h, the Kings' streak). Read the era module's spawn code in the server tree and schedule from it; skip Kings if the server's King system turns out to be item-pop only (log once why).
- Keep basic claim manners: never take a mob a real player has already claimed. Otherwise bots may hunt freely; no weekly cap.
- **Some citizens live in Jeuno** (`CITIZEN_ZONE`-style setting allowing Jeuno, so Jeuno citizens gossip about this group the same way WG made other cities' citizens talk about theirs).
- Pop items: don't trade force-pop items (they aren't hunted from drops here) unless a later decision changes it.

## Rules
Work only here. Don't commit; don't touch `settings/bots.lua`; add every new key to the example file with a one-line comment, read with `settingOr`. Client packets only. Never launch the game. The manager compiles after you. Write `JOB_HA_NOTES.md` (each change with `file:line`, the NM table's source, key-off behaviour) and `JOB_HA_TEST.json` (vana-tester format, see `JOB_KA.md`: a real player of suitable level online gets the "want in?" tell before a spawn, says yes, and is invited).
