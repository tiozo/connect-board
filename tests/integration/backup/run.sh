#!/usr/bin/env bash
# Backs up a database, moves the file to another folder, and restores it into an empty database.
set -euo pipefail
export MSYS_NO_PATHCONV=1

cd "$(dirname "$0")/../../.."
NAME="connect-board-backup-test-$$"
IMAGE="${IMAGE:-connect-board-server:dev}"
cleanup() {
    docker rm -f "$NAME" >/dev/null 2>&1 || true
    docker network rm "$NAME" >/dev/null 2>&1 || true
}
trap cleanup EXIT

[ -n "${SKIP_BUILD:-}" ] || docker build -q -f deploy/Dockerfile -t "$IMAGE" . >/dev/null
docker network create "$NAME" >/dev/null
docker run --rm -d --name "$NAME" --network "$NAME" -e POSTGRES_PASSWORD=test postgres:17-alpine >/dev/null
for _ in $(seq 1 30); do
    docker exec "$NAME" pg_isready -h 127.0.0.1 -U postgres >/dev/null 2>&1 && break
    sleep 1
done
sql() { docker exec -i "$NAME" psql -U postgres -d "$1" -v ON_ERROR_STOP=1 -qtA; }
echo 'CREATE DATABASE original' | sql postgres
echo 'CREATE DATABASE restored' | sql postgres
sql original < server/db/001_initial.sql >/dev/null
sql original <<'SQL'
INSERT INTO accounts (id, display_name) VALUES
    ('11111111-1111-4111-8111-111111111111', 'Alice'), ('22222222-2222-4222-8222-222222222222', 'Bob');
INSERT INTO friendships (account_low, account_high)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222');
INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'PrivateNote', gen_random_uuid(), sha256('note'));
SQL

docker run --rm --network "$NAME" -e HOST="postgresql://postgres:test@$NAME:5432" "$IMAGE" bash -euc '
    cd /tmp; echo backup-test-key > key
    export BACKUP_KEY_FILE=key
    CB_DATABASE_URL="$HOST/original" BACKUP_DIR=/tmp/first connect-board-backup
    if ls first/*.part 2>/dev/null; then echo "FAIL: unfinished backup left behind"; exit 1; fi
    cp -r first second; rm -r first
    export BACKUP_FILE="$(ls second/*.enc)"
    CB_DATABASE_URL="$HOST/restored" connect-board-restore
    # A changed file must be refused.
    echo x >> "$BACKUP_FILE"
    if CB_DATABASE_URL="$HOST/restored" connect-board-restore >/dev/null 2>&1; then
        echo "FAIL: a changed backup was accepted"; exit 1
    fi
'
result="$(echo "SELECT (SELECT count(*) FROM accounts), (SELECT count(*) FROM friendships), (SELECT count(*) FROM posts)" | sql restored | tr -d '\r')"
if [ "$result" != "2|1|0" ]; then
    echo "FAIL: expected 2 accounts, 1 friendship and no posts, got $result" >&2
    exit 1
fi
echo "Backup and restore passed"
