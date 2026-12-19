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
migrate() { docker run --rm --network "$NAME" -e CB_DATABASE_URL="postgresql://postgres:test@$NAME:5432/original" "$@" connectboard-migrate; }
migrate "$IMAGE"
# A second run applies nothing, and a failing file leaves nothing behind.
if migrate "$IMAGE" 2>&1 | grep Applied; then echo "FAIL: a database file ran twice" >&2; exit 1; fi
if docker run --rm --network "$NAME" -e CB_DATABASE_URL="postgresql://postgres:test@$NAME:5432/original" -e CB_MIGRATIONS=/tmp/db "$IMAGE" \
    bash -c 'mkdir /tmp/db; echo "CREATE TABLE half (id int); SELECT nonsense;" > /tmp/db/003_bad.sql; connectboard-migrate' 2>/dev/null; then
    echo "FAIL: a broken database file was accepted" >&2; exit 1
fi
[ "$(echo "SELECT to_regclass('half') IS NULL, count(*) FROM schema_migrations" | sql original | tr -d '\r')" = "t|2" ] \
    || { echo "FAIL: a broken database file left changes behind" >&2; exit 1; }
sql original <<'SQL'
INSERT INTO accounts (id, display_name) VALUES
    ('11111111-1111-4111-8111-111111111111', 'Alice'), ('22222222-2222-4222-8222-222222222222', 'Bob');
INSERT INTO friendships (account_low, account_high)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222');
INSERT INTO invitations (code, inviter_id) VALUES ('CB-PRIVATE', '11111111-1111-4111-8111-111111111111');
INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'PrivateNote', gen_random_uuid(), sha256('note'));
SQL

docker run --rm --network "$NAME" -e HOST="postgresql://postgres:test@$NAME:5432" "$IMAGE" bash -euc '
    cd /tmp
    export BACKUP_KEY="$(age-keygen 2>/dev/null | grep AGE-SECRET-KEY)"
    mkdir first; touch -d "8 days ago" first/connect-board-old.dump.age; touch -d "6 days ago" first/connect-board-recent.dump.age
    CB_DATABASE_URL="$HOST/original" BACKUP_DIR=/tmp/first connect-board-backup
    [ ! -e first/connect-board-old.dump.age ] || { echo "FAIL: an old backup was kept"; exit 1; }
    rm first/connect-board-recent.dump.age
    CB_DATABASE_URL="$HOST/original" BACKUP_DIR=/tmp/first connect-board-test-restore
    if ls first/*.part 2>/dev/null; then echo "FAIL: unfinished backup left behind"; exit 1; fi
    cp -r first second; rm -r first
    export BACKUP_FILE="$(ls second/*.age)"
    CB_DATABASE_URL="$HOST/restored" connect-board-restore
    # One changed byte, extra data or another key must be refused.
    refused() { if CB_DATABASE_URL="$HOST/restored" connect-board-restore >/dev/null 2>&1; then echo "FAIL: accepted $1"; exit 1; fi; }
    BACKUP_KEY="$(age-keygen 2>/dev/null | grep AGE-SECRET-KEY)" refused "another key"
    good="$BACKUP_FILE"; export BACKUP_FILE=/tmp/changed
    cp "$good" changed; echo x >> changed; refused "extra data"
    cp "$good" changed; size="$(stat -c %s changed)"
    old="$(tail -c 100 changed | head -c 1 | od -An -tu1 | tr -d " ")"
    printf "\\$(printf %03o $((old ^ 1)))" | dd of=changed bs=1 seek=$((size - 100)) conv=notrunc status=none
    refused "a changed byte"
'
result="$(echo "SELECT (SELECT count(*) FROM accounts), (SELECT count(*) FROM friendships), (SELECT count(*) FROM posts), (SELECT count(*) FROM invitations), has_table_privilege('connectboard_app', 'accounts', 'INSERT')" | sql restored | tr -d '\r')"
if [ "$result" != "2|1|0|0|t" ]; then
    echo "FAIL: expected 2 accounts, 1 friendship, no posts or invitations, and working app rights, got $result" >&2
    exit 1
fi
echo "Backup and restore passed"
