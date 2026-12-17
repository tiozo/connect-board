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
    postgres:16-alpine >/dev/null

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

docker exec -i "$PG_CONTAINER" psql -U postgres -d connect_board_test -v ON_ERROR_STOP=1 -f - \
    < "$REPO_ROOT/server/db/001_initial.sql" >/dev/null

(
    cd "$REPO_ROOT"
    docker build -f tests/integration/server/Dockerfile -t connect-board-server-test .
)

docker run --rm --network "$NETWORK" \
    -e CB_DATABASE_URL="postgresql://postgres:test@postgres:5432/connect_board_test" \
    connect-board-server-test
