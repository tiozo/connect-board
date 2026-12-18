#!/usr/bin/env bash
# Runs two app clients against the real server on a fresh, disposable database.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$REPO_ROOT"
export MSYS_NO_PATHCONV=1
PROJECT="connect-board-e2e-$$"
# Port 0 picks a free host port, so this can run next to the dev server.
export CB_DEV_PORT=0
compose() { docker compose -p "$PROJECT" -f dev/compose.yaml "$@"; }
trap 'compose down --volumes >/dev/null 2>&1 || true' EXIT

# Both images build at once.
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test . &
APP_BUILD=$!
compose up --build --detach --wait
wait "$APP_BUILD"

CB_E2E_CODE="$(compose exec -T server connectboard-invite | tr -d '\r')"
docker run --rm --network "${PROJECT}_default" \
    -e CB_E2E_URL=http://server:8080 -e CB_E2E_CODE="$CB_E2E_CODE" \
    connect-board-mobile-test /build/mobile/connectboard_e2e
