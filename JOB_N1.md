# Job N1: wire tonight's jobs together and review the merged batch for build errors (2026-11-25)

This folder is lsb-bots on branch `cocien/test-batch-night`: Job V (party builder) + X (checks) + the camp table +
Y (camps by level) + JC (job changes) + Z2 (fishing, crafting) + W/W2 (split map) + Z1/Z1b (free-bot activities),
merged. Each job's spec and notes are the `JOB_*.md` files here (V, X, Y, JC, Z2, W, W2, Z1, Z1B). Nobody can build
this on this PC, so this job is the build check. Server source: `..\freetail-server` (read only).

## 1. Wire Z1 to Z2
- Z1's picker has stubs `// Z2: startFishing` / `// Z2: startCrafting` that return false. Replace them with Z2's
  real `startFishing` / `startCrafting` and make Z1 track those trips as its Fish / Craft activities (start, the
  per-tick handler, stop and the reason, the census). Z2's own `FISH_CHANCE` / `CRAFT_CHANCE` path where
  `startGather` is tried must not also fire when `ACTIVITIES` is on (one owner per trip); with `ACTIVITIES` off, Z2's
  chance path works as Z2 wrote it.
- Z2 stores a missing ingredient on `Bot::needItem`; Z1 farms `Bot::wantedItem`. Make them one field (keep
  `wantedItem`), so a failed craft leads to farming that item.
- Z1 and JC both act on a free bot in town (JC's town-stop job roll; Z1's picker). A job change must happen before a
  pick, never in the middle of a trip. Check the order and fix it if needed.
- Y and Z1 both use `kCamps`; JC sends a low new job to a starting area; Z1's solo uses camps. Make sure a bot that JC
  just put on a level-1 job is not sent by Z1 to a camp it cannot solo.

## 2. Build review
Read every changed file as the compiler would, across the merge: each declaration in `bots.h` has exactly one
definition; signatures match between `bots.h` and the .cpp (Z2 and W both changed `bots.h`); functions used in one
file but defined in another file's anonymous namespace (Z2 copied `neighborZones`; check for others); duplicate
names now in the same translation unit; missing `#include`s for server types used (`DropList_t`, fishing and synth
packet types, `petutils`, `blueutils`, `puppetutils`, `jobpointutils`...); C++ features the server's compiler flags
allow (see `..\freetail-server\CMakeLists.txt` / `cmake/`); `settings::get` keys spelled the same in code and in
`settings/bots.lua.example`; `db::preparedStmt` only with string literals. Fix every real error you find.

## Rules
- Edit only bot_*.cpp, bots.h, settings/bots.lua.example in this folder. Never edit `bot_camps_data.h`,
  `..\freetail-server`, or other folders. No git commands that change anything.
- No behaviour changes beyond section 1 and real build fixes.
- Write `JOB_N1_NOTES.md`: each wiring change and each build fix (file:line, why), and anything you suspect but
  could not settle without a compiler.
