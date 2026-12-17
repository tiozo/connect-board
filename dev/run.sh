#!/usr/bin/env bash
set -euo pipefail

DEV_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$DEV_DIR/.." && pwd)"
# Stop Git Bash from rewriting container paths.
export MSYS_NO_PATHCONV=1
cd "$REPO_ROOT"

case "${1:-}" in
    server)
        bash dev/token.sh --keys-only
        docker compose -f dev/compose.yaml up --build --detach --wait
        echo "Server: http://127.0.0.1:${CB_DEV_PORT:-8080}"
        ;;
    app)
        name="${2:?usage: dev/run.sh app <name>}"
        token="$(bash dev/token.sh "$name")"
        mkdir -p dev/attachments
        attachments="$DEV_DIR/attachments"
        display="${DISPLAY:-:0}"
        x11=/tmp/.X11-unix
        if command -v cygpath >/dev/null 2>&1; then
            attachments="$(cygpath -w "$attachments")"
            display=:0
            x11=/run/desktop/mnt/host/wslg/.X11-unix
        fi
        docker build -f tests/mobile/Dockerfile --target dev-app -t connect-board-app:dev .
        CB_DEV_TOKEN="$token" docker run --rm \
            --network connect-board-dev_default \
            -e CB_DEV_TOKEN -e CB_DEV_SERVER=http://server:8080 \
            -e DISPLAY="$display" \
            -v "$x11:/tmp/.X11-unix" \
            -v "$attachments:/root/attachments:ro" \
            connect-board-app:dev
        ;;
    stop)
        docker compose -f dev/compose.yaml down
        ;;
    reset)
        docker compose -f dev/compose.yaml down --volumes
        ;;
    *)
        echo "usage: dev/run.sh server | app <name> | stop | reset" >&2
        exit 2
        ;;
esac
