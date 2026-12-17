#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
MIGRATION="$REPO_ROOT/server/db/001_initial.sql"
CONTAINER="connect-board-db-test-$$"
TMP_DIR="$(mktemp -d)"

cleanup() {
    docker rm -f "$CONTAINER" >/dev/null 2>&1 || true
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT

psql_exec() {
    local db="$1"
    shift
    docker exec -i "$CONTAINER" psql -U postgres -d "$db" -v ON_ERROR_STOP=1 "$@"
}

apply_sql() {
    local db="$1"
    local file="$2"
    docker exec -i "$CONTAINER" psql -U postgres -d "$db" -v ON_ERROR_STOP=1 -f - < "$file" >/dev/null
}

assert_sql() {
    local db="$1"
    local label="$2"
    local expected="$3"
    local query="$4"
    local actual
    actual="$(docker exec "$CONTAINER" psql -U postgres -d "$db" -v ON_ERROR_STOP=1 -tAc "$query" | tr -d '\r\n')"
    if [[ "$actual" != "$expected" ]]; then
        echo "FAIL: $label (expected [$expected], got [$actual])" >&2
        exit 1
    fi
    echo "ok: $label"
}

echo "Starting disposable PostgreSQL 16 instance"
docker run --rm -d --name "$CONTAINER" \
    -e POSTGRES_PASSWORD=test \
    -e POSTGRES_DB=postgres \
    postgres:16-alpine >/dev/null

for _ in $(seq 1 30); do
    if docker exec "$CONTAINER" pg_isready -h 127.0.0.1 -U postgres >/dev/null 2>&1; then
        break
    fi
    sleep 1
done
if ! docker exec "$CONTAINER" pg_isready -h 127.0.0.1 -U postgres >/dev/null 2>&1; then
    echo "FAIL: PostgreSQL did not become ready" >&2
    exit 1
fi

DB_VERSION="$(docker exec "$CONTAINER" psql -U postgres -d postgres -tAc 'SELECT version()' | tr -d '\r')"
echo "Database version: $DB_VERSION"

docker exec "$CONTAINER" createdb -U postgres connect_board_test
apply_sql connect_board_test "$MIGRATION"
echo "ok: migration applied"

if ! apply_sql connect_board_test "$SCRIPT_DIR/schema_checks.sql"; then
    echo "FAIL: schema checks failed" >&2
    exit 1
fi
echo "ok: schema checks"

docker exec "$CONTAINER" createdb -U postgres connect_board_failure_test
{
    sed '/^COMMIT;[[:space:]]*$/d' "$MIGRATION"
    echo "DO \$do\$ BEGIN RAISE EXCEPTION 'forced migration failure'; END \$do\$;"
    echo "COMMIT;"
} | docker exec -i "$CONTAINER" psql -U postgres -d connect_board_failure_test -v ON_ERROR_STOP=1 -f - >"$TMP_DIR/failure.log" 2>&1 && {
    echo "FAIL: forced migration failure test unexpectedly succeeded" >&2
    exit 1
}
grep -Eq 'ERROR: +forced migration failure[[:space:]]*$' "$TMP_DIR/failure.log" || {
    cat "$TMP_DIR/failure.log" >&2
    exit 1
}
assert_sql connect_board_failure_test "forced migration failure leaves no relations" "0" \
    "SELECT count(*) FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace WHERE n.nspname = 'public' AND c.relkind IN ('r','p','i','S','v','m')"
assert_sql connect_board_failure_test "forced migration failure leaves no custom types" "0" \
    "SELECT count(*) FROM pg_type t JOIN pg_namespace n ON n.oid = t.typnamespace WHERE n.nspname = 'public' AND t.typtype IN ('e','c','d') AND t.typname NOT LIKE '\\_%'"

docker exec "$CONTAINER" createdb -U postgres connect_board_acceptance_test
apply_sql connect_board_acceptance_test "$MIGRATION"
apply_sql connect_board_acceptance_test "$SCRIPT_DIR/acceptance_tx.sql"
apply_sql connect_board_acceptance_test "$SCRIPT_DIR/acceptance_checks.sql"
echo "ok: sequential acceptance checks"

docker exec "$CONTAINER" createdb -U postgres connect_board_race_test
apply_sql connect_board_race_test "$MIGRATION"
apply_sql connect_board_race_test "$SCRIPT_DIR/acceptance_tx.sql"

psql_exec connect_board_race_test -f - >/dev/null <<'SQL'
INSERT INTO accounts (id, issuer, subject, email, display_name) VALUES
    ('a1000000-0000-4000-8000-000000000001', 'https://id.example', 'race-inviter', 'ri@example.com', 'Race Inviter'),
    ('b1000000-0000-4000-8000-000000000001', 'https://id.example', 'race-bob', 'rb@example.com', 'Race Bob'),
    ('c1000000-0000-4000-8000-000000000001', 'https://id.example', 'race-carol', 'rc@example.com', 'Race Carol'),
    ('a2000000-0000-4000-8000-000000000001', 'https://id.example', 'race-alice2', 'ra2@example.com', 'Race Alice Two'),
    ('b2000000-0000-4000-8000-000000000001', 'https://id.example', 'race-bob2', 'rb2@example.com', 'Race Bob Two');

INSERT INTO invitations (code, inviter_id) VALUES
    ('RACE-ONE', 'a1000000-0000-4000-8000-000000000001'),
    ('RACE-AB', 'a2000000-0000-4000-8000-000000000001'),
    ('RACE-BA', 'b2000000-0000-4000-8000-000000000001');
SQL

race_psql() {
    docker exec "$CONTAINER" psql -U postgres -d connect_board_race_test -v ON_ERROR_STOP=1 -qAt \
        -c "SET statement_timeout = '15s'" "$@"
}

# Publish readiness only after the holder has acquired its locks. The holder
# cannot commit until PostgreSQL reports the other session blocked behind it.
contend() {
    local holder=$1 code=$2 account=$3 expected=$4 rc=0
    race_psql -c "BEGIN; $holder; SELECT pg_advisory_xact_lock(713);
        DO \$\$ DECLARE deadline timestamptz; BEGIN
            WHILE NOT EXISTS (SELECT FROM pg_locks WHERE NOT granted
                AND pg_backend_pid() = ANY(pg_blocking_pids(pid))) LOOP
                PERFORM pg_sleep(0.02);
            END LOOP;
            SELECT expires_at INTO STRICT deadline FROM invitations WHERE code = '$code';
            IF clock_timestamp() >= deadline THEN RAISE EXCEPTION 'wait started too late'; END IF;
            IF '$code' = 'WAIT-EXPIRE' THEN PERFORM pg_sleep_until(deadline); END IF;
        END \$\$; COMMIT;" >/dev/null &
    local pid=$!
    race_psql -c "DO \$\$ BEGIN
        WHILE NOT EXISTS (SELECT FROM pg_locks WHERE locktype = 'advisory' AND objid = 713 AND granted) LOOP
            PERFORM pg_sleep(0.02);
        END LOOP;
    END \$\$" -c "SELECT accept_invitation('$code', '$account')" >"$TMP_DIR/waiter.log" 2>&1 || rc=$?
    wait "$pid"
    if [[ $expected == success && $rc == 0 ]]; then return; fi
    if [[ $rc == 1 ]] && grep -Eq "^ERROR: +${expected}[[:space:]]*$" "$TMP_DIR/waiter.log"; then return; fi
    echo "FAIL: $code expected $expected, got exit $rc" >&2
    cat "$TMP_DIR/waiter.log" >&2
    exit 1
}

carol=c1000000-0000-4000-8000-000000000001
race_psql -c "INSERT INTO invitations (code, inviter_id, created_at, expires_at) VALUES
    ('WAIT-EXPIRE', 'a1000000-0000-4000-8000-000000000001', now() - interval '24 hours' + interval '4 seconds', now() + interval '4 seconds')"
contend "SELECT id FROM invitations WHERE code = 'WAIT-EXPIRE' FOR UPDATE" WAIT-EXPIRE "$carol" invitation_unavailable
assert_sql connect_board_race_test 'expired during wait, no writes' 1 \
    "SELECT count(*) FROM invitations WHERE code = 'WAIT-EXPIRE' AND accepted_at IS NULL AND acceptor_id IS NULL AND NOT EXISTS (SELECT FROM friendships)"

contend "SELECT accept_invitation('RACE-ONE', 'b1000000-0000-4000-8000-000000000001')" RACE-ONE "$carol" invitation_unavailable
assert_sql connect_board_race_test "one-code race created exactly one friendship" "1" "SELECT count(*) FROM friendships"
assert_sql connect_board_race_test "one-code race consumed the single invitation once" "1" \
    "SELECT count(*) FROM invitations WHERE code = 'RACE-ONE' AND acceptor_id = 'b1000000-0000-4000-8000-000000000001' AND accepted_at IS NOT NULL"
assert_sql connect_board_race_test "one-code race friendship matches the accepted pair" "1" \
    "SELECT count(*) FROM friendships f JOIN invitations i ON i.code = 'RACE-ONE' AND i.acceptor_id IS NOT NULL AND f.account_low = LEAST(i.inviter_id, i.acceptor_id) AND f.account_high = GREATEST(i.inviter_id, i.acceptor_id)"

contend "SELECT accept_invitation('RACE-AB', 'b2000000-0000-4000-8000-000000000001')" RACE-BA a2000000-0000-4000-8000-000000000001 already_friends
assert_sql connect_board_race_test "reciprocal race created one canonical friendship" "1" \
    "SELECT count(*) FROM friendships WHERE account_low = 'a2000000-0000-4000-8000-000000000001' AND account_high = 'b2000000-0000-4000-8000-000000000001'"
assert_sql connect_board_race_test "reciprocal race accepted exactly one invitation" "1" \
    "SELECT count(*) FROM invitations WHERE code = 'RACE-AB' AND acceptor_id = 'b2000000-0000-4000-8000-000000000001' AND accepted_at IS NOT NULL"
assert_sql connect_board_race_test "reciprocal race loser left invitation untouched" "1" \
    "SELECT count(*) FROM invitations WHERE code = 'RACE-BA' AND acceptor_id IS NULL AND accepted_at IS NULL"

race_psql -c "INSERT INTO invitations (code, inviter_id) VALUES ('WAIT-VALID', 'a1000000-0000-4000-8000-000000000001')"
contend "SELECT id FROM invitations WHERE code = 'WAIT-VALID' FOR UPDATE" WAIT-VALID "$carol" success
assert_sql connect_board_race_test 'before-expiry wait succeeded' 1 \
    "SELECT count(*) FROM invitations i JOIN friendships f ON f.account_low = i.inviter_id AND f.account_high = i.acceptor_id WHERE code = 'WAIT-VALID' AND acceptor_id = '$carol' AND accepted_at < expires_at"

echo "All database checks passed"
