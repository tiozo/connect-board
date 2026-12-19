#!/usr/bin/env bash
# Replaces the contents of a database with a backup. Either everything is restored or nothing is.
set -euo pipefail

: "${CB_DATABASE_URL:?CB_DATABASE_URL is required}"
: "${BACKUP_FILE:?BACKUP_FILE is required}"
: "${BACKUP_KEY:?BACKUP_KEY is required}"

umask 077
dump="$(mktemp)"
trap 'rm -f "$dump"' EXIT
# Opened completely first, because age reports a changed file only when it reaches the change.
age -d -i <(printf '%s\n' "$BACKUP_KEY") -o "$dump" "$BACKUP_FILE"
pg_restore --clean --if-exists --no-owner --single-transaction --dbname="$CB_DATABASE_URL" "$dump"
echo "Restore completed"
