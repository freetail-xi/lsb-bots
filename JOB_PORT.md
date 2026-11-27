# Job PORT: our bot chain onto current Freetail (LSB's YAML enums) (2026-11-27)

This worktree is our bot chain (through missions stage (c) and MX) **in the middle of a merge** with `origin/freetail`, which has Catmato's PR #10 "Use LSB's new YAML enums: xi::Container, xi::TargetType, xi::Title" (`PR10_ENUM_RENAMES.diff`, the exact upstream change). The server these files compile against is now current Freetail (`/home/cocien/src/server-grokbuild`, commit aeb5fc5b2b, read only), where LSB moved several old enums/macros to generated `xi::` enums.

## What to do
1. **Resolve the merge conflicts** (`git diff --name-only --diff-filter=U`): keep **our** logic (HEAD) and apply upstream's renames to it. Don't commit; the manager commits.
2. **Port every file in this module** to the new names, not just the conflicted lines: our chain added a lot of code that still uses old names (`LOC_INVENTORY` and the other `LOC_*` containers, `TARGET_*`, `TITLE_*`, and anything else LSB renamed). Find the mapping from `PR10_ENUM_RENAMES.diff` and from the current server headers (search `/home/cocien/src/server-grokbuild/src` and its generated enum headers, e.g. `build/**/generated*` or `src/common/enums`/`xi::` headers, for `enum class Container`, `TargetType`, `Title`, and any other enum LSB moved to YAML since 837015797f: check `git -C /home/cocien/src/server-grokbuild log --oneline 837015797f..aeb5fc5b2b -- src` for "Port … to YAML"). Watch the casts: `xi::Container` is an enum class, so places that pass it as a `uint8` or index arrays need `static_cast` or the server's helpers, as Cat's diff does.
3. Also check any other server API our chain calls that changed between 837015797f and aeb5fc5b2b (function renames, signatures in `CCharEntity`, `CParty`, `charutils`, `itemutils`, `battlefield`, packets). Use `git -C /home/cocien/src/server-grokbuild diff 837015797f..aeb5fc5b2b -- src/map/<file>.h` on headers our code includes.
4. Write `tools/port_enums.sh`: a reusable script (sed/perl) that applies the same renames to any bot file. The manager will run it on later jobs written against the old server.
5. Write `JOB_PORT_NOTES.md`: the rename table (old → new), the other API changes found, and anything you weren't sure of.

## Rules
- Work only in this worktree; don't commit or push. Don't change behaviour: names and casts only.
- Never launch the game client. You cannot compile here; the manager compiles after you and will send you compiler errors to fix.
