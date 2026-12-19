#!/usr/bin/env bash
# Proves that the newest backup works, by restoring it into a temporary database.
set -euo pipefail

: "${CB_DATABASE_URL:?CB_DATABASE_URL is required}"
: "${BACKUP_DIR:?BACKUP_DIR is required}"

newest="$(find "$BACKUP_DIR" -maxdepth 1 -name 'connect-board-*.dump.age' -mtime -2 | sort | tail -n 1)"
[ -n "$newest" ] || { echo "There is no backup from the last two days." >&2; exit 1; }
drop() { psql -q "$CB_DATABASE_URL" -c 'SET client_min_messages = warning' -c 'DROP DATABASE IF EXISTS restore_test'; }
drop
trap drop EXIT
psql -q "$CB_DATABASE_URL" -c 'CREATE DATABASE restore_test'
test_url="${CB_DATABASE_URL%/*}/restore_test"
CB_DATABASE_URL="$test_url" BACKUP_FILE="$newest" connect-board-restore
result="$(psql -qtA "$test_url" -c 'SELECT (SELECT count(*) FROM accounts), (SELECT count(*) FROM posts) + (SELECT count(*) FROM invitations)')"
[ "${result#*|}" = 0 ] || { echo "The backup holds posts or invitations." >&2; exit 1; }
echo "Backup works: ${result%|*} accounts in $(basename "$newest")"
