# Job NJ notes: a group bot at level 1 in Jeuno (Benedicte)

Grok's pass was cut off by the Cursor usage limit, and its review found six important problems in the new levelling walk (`steerLowJob`). Claude parked that walk and shipped a narrow fix (2026-11-29). The full Grok diff is saved at `~/src/grok-queue/parked/nj-steerLowJob.diff`, with its review, for a later job.

## Cause
- **"RDM1/WHM50":** a log line only. The server caps the equipped support job at `map.SUBJOB_RATIO` (`CBattleEntity::SetSLevel`), so `/check` and the party list already showed the capped level. `takeJob`'s "changes job" line printed the job's stored level instead. It now prints `GetSLevel()`.
- **A level-1 group member in Jeuno:** `reviewJob`'s extra-job roll (`JOB_LEVEL_EXTRA_CHANCE`) switched a Harem BRD48 to RDM1 while she stayed in the group's home city.

## Change
`reviewJob`: a group member (`botCohort != 0`: Keystone, Yamato, Famiglia, the Harem) keeps its home job instead of taking an extra or support job below the solo band (`max(SOLO_BELOW, 10)`). Pool bots are unchanged: they still take extra jobs and level them in starter areas as before.

## Parked
The full "a new job travels to a starter area and levels there, then rejoins the group at its band" plan. Its review found:
- a soloPlace lookup loop;
- leaving without a weapon or armour;
- gear deletion with PLAYER_ITEMS off;
- a walk home during the retry hold;
- overriding activities;
- returning to the group at 10.
