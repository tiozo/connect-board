#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
PG_CONTAINER="connect-board-server-pg-$$"
NETWORK="connect-board-server-net-$$"

cleanup() {
    docker rm -f "$PG_CONTAINER" >/dev/null 2>&1 || true
    docker network rm "$NETWORK" >/dev/null 2>&1 || true
}
trap cleanup EXIT

docker network create "$NETWORK" >/dev/null
docker run --rm -d --name "$PG_CONTAINER" \
    --network "$NETWORK" \
    --network-alias postgres \
    -e POSTGRES_PASSWORD=test \
    -e POSTGRES_DB=connect_board_test \
    postgres:17-alpine >/dev/null

for _ in $(seq 1 30); do
    if docker exec "$PG_CONTAINER" pg_isready -h 127.0.0.1 -U postgres -d connect_board_test >/dev/null 2>&1; then
        break
    fi
    sleep 1
done
if ! docker exec "$PG_CONTAINER" pg_isready -h 127.0.0.1 -U postgres -d connect_board_test >/dev/null 2>&1; then
    echo "FAIL: PostgreSQL did not become ready" >&2
    exit 1
fi

{ cat "$REPO_ROOT"/server/db/*.sql; echo "ALTER ROLE connectboard_app LOGIN PASSWORD 'test';"; } \
    | docker exec -i "$PG_CONTAINER" psql -U postgres -d connect_board_test -v ON_ERROR_STOP=1 -f - >/dev/null

(
    cd "$REPO_ROOT"
    docker build -f tests/integration/server/Dockerfile -t connect-board-server-test .
)

# The test functions are dealt out to several runs at once. Each run has its own database, so one
# cannot see another's data.
SHARDS="${SHARDS:-6}"
PROGRAM=/build/server/connectboard_server_tests
mapfile -t FUNCTIONS < <(docker run --rm --entrypoint "//build/server/connectboard_server_tests" connect-board-server-test -functions 2>&1 | tr -d '\r' | sed -n 's/()$//p')
if [ "${#FUNCTIONS[@]}" -eq 0 ]; then
    echo "FAIL: no server tests found" >&2
    exit 1
fi

LOGS="$(mktemp -d)"
PIDS=()
for shard in $(seq 0 $((SHARDS - 1))); do
    picked=()
    for index in "${!FUNCTIONS[@]}"; do
        if [ $((index % SHARDS)) -eq "$shard" ]; then
            picked+=("${FUNCTIONS[$index]}")
        fi
    done
    [ "${#picked[@]}" -gt 0 ] || continue
    docker exec "$PG_CONTAINER" createdb -U postgres -T connect_board_test "shard_$shard"
    # The tests use the server's limited login, which proves that it is allowed enough.
    MSYS_NO_PATHCONV=1 docker run --rm --network "$NETWORK" \
        -e CB_DATABASE_URL="postgresql://connectboard_app:test@postgres:5432/shard_$shard" \
        connect-board-server-test timeout 120 "$PROGRAM" "${picked[@]}" > "$LOGS/$shard.log" 2>&1 &
    PIDS+=("$!")
done

failed=0
for pid in "${PIDS[@]}"; do
    wait "$pid" || failed=1
done
cat "$LOGS"/*.log
rm -r "$LOGS"
if [ "$failed" -ne 0 ]; then
    echo "FAIL: server tests" >&2
    exit 1
fi
echo "All ${#FUNCTIONS[@]} server test functions passed"
