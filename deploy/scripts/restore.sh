#!/usr/bin/env bash
set -euo pipefail

: "${CB_DATABASE_URL:?CB_DATABASE_URL is required}"
: "${BACKUP_FILE:?BACKUP_FILE is required}"
: "${BACKUP_KEY_FILE:?BACKUP_KEY_FILE is required}"

(cd "$(dirname "$BACKUP_FILE")" && sha256sum -c "$(basename "$BACKUP_FILE").sha256")
openssl enc -d -aes-256-cbc -pbkdf2 -pass "file:$BACKUP_KEY_FILE" -in "$BACKUP_FILE" \
    | pg_restore --clean --if-exists --no-owner --no-privileges --dbname="$CB_DATABASE_URL"
echo "Restore completed"
