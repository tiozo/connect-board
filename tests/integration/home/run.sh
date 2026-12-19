#!/usr/bin/env bash
# Rehearses the home server on this computer: install, use, failed update, backup and restore.
# Needs the images connect-board-server:dev and connect-board-mobile-test, or BUILD=1 to make them.
set -euo pipefail
export MSYS_NO_PATHCONV=1

cd "$(dirname "$0")/../../.."
export COMPOSE_PROJECT_NAME="connect-board-home-test-$$" CB_PORT=0
TAG="hometest-$$"
TMP_DIR="$(mktemp -d)"
cp -r deploy/home "$TMP_DIR/home"
export CB_SECRETS="$TMP_DIR/secrets"
if command -v cygpath >/dev/null 2>&1; then CB_SECRETS="$(cygpath -m "$CB_SECRETS")"; fi
board() { bash "$TMP_DIR/home/connect-board.sh" "$@"; }
service() { echo "$COMPOSE_PROJECT_NAME-$1-1"; }
sql() { docker exec "$(service postgres)" psql -U connectboard -d connect_board -qtAc "$1" | tr -d '\r'; }
fail() { echo "FAIL: $1" >&2; exit 1; }
cleanup() {
    docker rm -f "$COMPOSE_PROJECT_NAME-apps" >/dev/null 2>&1 || true
    CB_VERSION=none docker compose -f "$TMP_DIR/home/compose.yaml" --profile jobs down --volumes >/dev/null 2>&1 || true
    docker rmi "connect-board-server:$TAG" "connect-board-server:$TAG-broken" >/dev/null 2>&1 || true
    rm -rf "${TMP_DIR:?}"
}
trap cleanup EXIT

if [ -n "${BUILD:-}" ]; then
    docker build -q -f deploy/Dockerfile -t connect-board-server:dev . >/dev/null
    docker build -q -f tests/mobile/Dockerfile -t connect-board-mobile-test . >/dev/null
fi
docker tag connect-board-server:dev "connect-board-server:$TAG"

board init http://server:8080 "$TAG"
if board init http://server:8080 "$TAG" 2>/dev/null; then fail "a second init replaced the passwords"; fi
board update "$TAG"
echo "ok: installed"

invite="$(board invite | tr -d '\r')"
# Runs beside the checks below, which don't touch its accounts.
docker run --rm --name "$COMPOSE_PROJECT_NAME-apps" --network "${COMPOSE_PROJECT_NAME}_edge" -e CB_E2E_URL=http://server:8080 -e CB_E2E_CODE="$invite" \
    connect-board-mobile-test /build/mobile/connectboard_e2e > "$TMP_DIR/apps.log" 2>&1 &
apps=$!

# Tailscale reaches the server from the edge network and names the visitor. If a visitor sends the header
# too, that only adds to the front, and the last address counts.
answers="$(docker run --rm --network "${COMPOSE_PROJECT_NAME}_edge" postgres:17-alpine sh -c '
    ask() { wget -q -O /dev/null -S --header "X-Forwarded-For: $1" --post-data= http://server:8080/v1/auth/challenges 2>&1 | grep -o "HTTP/1.1 [0-9]*" | head -1 | cut -d" " -f2; }
    for i in $(seq 40); do ask 203.0.113.1; done | sort | uniq -c | tr -s " " | tr "\n" ";"
    echo "$(ask 203.0.113.1) $(ask 203.0.113.2) $(ask "203.0.113.3, 203.0.113.1")"')"
[ "$answers" = " 40 201;429 201 429" ] || fail "the limit per visitor does not work: $answers"
echo "ok: limits count per visitor"

port="$(docker port "$(service server)" 8080 | head -1)"
[ "${port%:*}" = 127.0.0.1 ] || fail "the port is open to other machines: $port"
large="$(head -c 20000000 /dev/zero | curl -s -o /dev/null -w '%{http_code}' -H 'Content-Type: multipart/form-data; boundary=x' --data-binary @- "http://$port/v1/posts" || true)"
[ "$large" = 413 ] || fail "a 20 MB upload got $large"
# The server's own way out is closed by the machine's firewall, so deploy.sh checks that there.
if docker exec "$(service postgres)" timeout 5 bash -c 'exec 3<>/dev/tcp/1.1.1.1/443' 2>/dev/null; then fail "the database can reach the internet"; fi
docker run --rm postgres:17-alpine nc -w 5 -z 1.1.1.1 443 || fail "the internet check itself does not work here"
[ -z "$(docker port "$(service postgres)")" ] || fail "the database has an open port"
echo "ok: only the server can be reached, and only from this machine"

url="$(docker exec "$(service server)" printenv CB_DATABASE_URL | tr -d '\r')"
for wish in "CREATE TABLE x (id int)" "DROP TABLE posts" "COPY accounts TO PROGRAM 'cat'" "CREATE ROLE x" "DELETE FROM schema_migrations"; do
    if docker exec "$(service server)" psql "$url" -qc "$wish" >/dev/null 2>&1; then fail "the server may run: $wish"; fi
done
if docker exec "$(service server)" env | grep -E "BACKUP_KEY|connectboard:"; then fail "the server holds administrator secrets"; fi
echo "ok: the server's login is limited"

wait "$apps" || { cat "$TMP_DIR/apps.log" >&2; fail "two app clients could not use the server"; }
grep Totals "$TMP_DIR/apps.log"
echo "ok: two app clients work"

sql "INSERT INTO accounts (display_name) VALUES ('Kept')"
docker build -q -t "connect-board-server:$TAG-broken" - >/dev/null <<DOCKER
FROM connect-board-server:$TAG
CMD ["false"]
DOCKER
if board update "$TAG-broken" >/dev/null 2>&1; then fail "a broken version was accepted"; fi
board status | tee "$TMP_DIR/status"
grep -q "Version: $TAG\$" "$TMP_DIR/status" && grep -q "Health: ok" "$TMP_DIR/status" || fail "the old version did not come back"
echo "ok: a failed update goes back to the old version"

board backup
board test-restore
file="$(board backups | tr -d '\r' | awk '/dump.age/ {print $NF}' | xargs -n 1 basename | tail -1)"
sql "UPDATE accounts SET display_name = 'Changed' WHERE display_name = 'Kept'"
board restore "$file"
[ "$(sql "SELECT count(*) FROM accounts WHERE display_name = 'Kept'")" = 1 ] || fail "the backup was not restored"
board status | grep -q "Health: ok" || fail "the server does not work after a restore"
board invite >/dev/null || fail "the server's login lost its rights in the restore"
echo "ok: backup and restore"

docker stop -t 5 "$(service postgres)" >/dev/null
board status | grep -q "Health: not ok" || fail "the health check missed a stopped database"
board start
board cleanup
board status | grep -q "Health: ok" || fail "the server did not recover"
echo "Home server rehearsal passed"
