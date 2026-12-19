#!/usr/bin/env bash
# BACKUP_KEY is a line made by age-keygen. Keep a copy away from the server: without it, no backup
# can be opened.
set -euo pipefail

: "${CB_DATABASE_URL:?CB_DATABASE_URL is required}"
: "${BACKUP_DIR:?BACKUP_DIR is required}"
: "${BACKUP_KEY:?BACKUP_KEY is required}"

umask 077
mkdir -p "$BACKUP_DIR"
target="$BACKUP_DIR/connect-board-$(date -u +%Y%m%dT%H%M%SZ).dump.age"
recipient="$(age-keygen -y <<< "$BACKUP_KEY")"
trap 'rm -f "$target.part"' EXIT
# Posts exist for 24 hours and must not outlive that in a backup, so only accounts, friendships,
# blocks and public keys are saved. Nobody stays signed in through a restore.
pg_dump --exclude-table-data=posts --exclude-table-data=media --exclude-table-data=media_purge_jobs \
    --exclude-table-data=sessions --exclude-table-data=login_challenges --exclude-table-data=invitations \
    --format=custom --no-owner --dbname="$CB_DATABASE_URL" \
    | age -r "$recipient" > "$target.part"
# Only a complete backup gets the final name.
mv "$target.part" "$target"
# A deleted nickname is gone from the backups too after a week.
find "$BACKUP_DIR" -maxdepth 1 -name 'connect-board-*.dump.*' -mtime +6 -delete
echo "Backup written: $target"
