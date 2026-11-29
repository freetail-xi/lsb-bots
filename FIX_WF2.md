# Job WF, part 2: the owner's answer for item 534 (2026-11-28)

The owner says: **Gausebit Wildgrass (item 534) drops from the flies in Meriphataud Mountains.**

1. Find those mobs and their drop row in the server data (`/home/cocien/src/server-grokbuild`, read only): `data/zones/meriphataud_mountains/mobs.yaml` and its drop lists, for the fly family (Crane Fly or similar). Confirm item 534 is in their drops, with the rate.
2. Make the Wounds feed step source it the player way: a farm want for item 534 at those mobs (the existing farm runner), sized to the feeds the quest needs, within the bot's level window. A bot too low for that zone waits (the backoff from part 1) or asks its party, rather than walking into mobs it can't kill.
3. Keep everything from part 1: no per-tick retry, the hour-long backoff on 'no source', and the cutscene fixes.
4. Add a "part 2" section to `JOB_WF_NOTES.md`.

The same house rules apply. Compile with `build_worktree` and self-review before you finish.
