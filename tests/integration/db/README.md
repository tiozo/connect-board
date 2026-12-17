# Database integration checks (Step 3)

Schema: `server/db/001_initial.sql` (single atomic transaction).
Verified database: PostgreSQL 16.15 on x86_64-pc-linux-musl (Alpine 15.2.0), via `postgres:16-alpine`.
Verification date: 2026-12-17.

## Reproduce

From the repository root:

```sh
bash tests/integration/db/run.sh
```

On Windows with Git Bash:

```powershell
& "C:\Program Files\Git\bin\bash.exe" "tests/integration/db/run.sh"
```

The script starts a disposable PostgreSQL container, applies the migration to fresh databases, runs the checks below, and removes the container and temporary files on exit. No external database is used.

## Files

- `schema_checks.sql`: constraint, reference, lifecycle, feed index, retry key, and ordering checks. Runs in a transaction and rolls back.
- `acceptance_tx.sql`: test-only acceptance transaction (`SELECT ... FOR UPDATE`, eligibility/expiry recheck, consume invitation, insert canonical friendship).
- `acceptance_checks.sql`: sequential canceled, expired, blocked (both directions), self, missing, duplicate-friendship, and success cases.
- `run.sh`: disposable instance setup, forced migration failure check, sequential checks, and two-connection race orchestration.

## Checks and outcomes

- Migration applied to a fresh database.
- Account provider identity uniqueness, deletion-state retention, and rejection of duplicate identity after deletion.
- Media kind/content-type pairing, GIF frame count, 10 MiB limit, storage key uniqueness, attachment/purge timestamps.
- Abandoned upload and pending purge job tracking, including survival of media and purge jobs after post deletion.
- Invitation code format, uniqueness, redisplay to inviter, exact 24-hour expiry, self-invite rejection, single acceptance pair, cancellation and expiry constraints.
- Canonical unique friendship pairs and directional blocks; self-links and invalid references rejected.
- Post sender/recipient distinctness, note/media requirement, nonblank 1–2,000 code-point notes (including Unicode code points), text/media/retry constraints, same-sender key reuse rejection, cross-sender key reuse acceptance, equal-timestamp ordering by `(created_at DESC, id DESC)`, and both feed index definitions.
- Verified the injected `forced migration failure` error before `COMMIT` and confirmed zero public relations and zero custom types.
- Sequential acceptance attempts for canceled, expired, blocked, self, missing, and duplicate-friendship cases left invitation and friendship state unchanged.
- Two-connection race for one invitation code produced exactly one winner, one consumed invitation, and one matching friendship; the losing acceptance failed with `invitation_unavailable`.
- Reciprocal race: Bob accepted `RACE-AB`; `RACE-BA` failed with `already_friends` and remained untouched. One canonical friendship persisted.
- Both races require an observed blocker via `pg_blocking_pids` within a 15-second statement timeout. The lock-wait regression reproduced a late acceptance before the fix. Afterward, release after expiry returned `invitation_unavailable` without writes; release before expiry succeeded.

Result: all checks passed. Rollback is discarding the disposable container; no production or host database state was modified.
