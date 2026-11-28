# Fix round: code review of job HN (2026-11-27)

`REVIEW_FINDINGS.md` in this directory lists bugs that a code review found in this job's uncommitted changes. Each has a file, line, summary, failure scenario and severity.

1. Check each finding against the code. If it is real, fix it as the summary suggests or in a better way. If it is wrong, say why in the notes.
2. Fix every `important` and every `nit`. Fix a `pre_existing` one only if it is small and safe.
3. Don't change behaviour beyond the findings. Keep the job's switches and defaults.
4. Add a "Review fixes" section to `JOB_HN_NOTES.md`: one line per finding, saying fixed (how) or not a bug (why).

## Rules
- Work only in this worktree. Don't commit or push. Don't touch `settings/bots.lua`.
- Never launch the game client. You can't compile here; the manager compiles and will send you any errors.
