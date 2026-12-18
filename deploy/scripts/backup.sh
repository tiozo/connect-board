#!/usr/bin/env bash
set -euo pipefail

: "${CB_DATABASE_URL:?CB_DATABASE_URL is required}"
: "${BACKUP_DIR:?BACKUP_DIR is required}"
: "${BACKUP_KEY_FILE:?BACKUP_KEY_FILE is required}"

mkdir -p "$BACKUP_DIR"
umask 077
stamp="$(date -u +%Y%m%dT%H%M%SZ)"
target="$BACKUP_DIR/connect-board-$stamp.dump.enc"
# Posts exist for 24 hours and must not outlive that in a backup, so only accounts, friendships,
# blocks, invitations and public keys are saved. Nobody stays signed in through a restore.
pg_dump --exclude-table-data=posts --exclude-table-data=media --exclude-table-data=media_purge_jobs \
    --exclude-table-data=sessions --exclude-table-data=login_challenges \
    --format=custom --no-owner --no-privileges --dbname="$CB_DATABASE_URL" \
    | openssl enc -aes-256-cbc -pbkdf2 -salt -pass "file:$BACKUP_KEY_FILE" -out "$target"
sha256sum "$target" > "$target.sha256"
echo "Backup written: $target"
