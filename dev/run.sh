#!/usr/bin/env bash
set -euo pipefail

DEV_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$DEV_DIR/.." && pwd)"
# Stop Git Bash from rewriting container paths.
export MSYS_NO_PATHCONV=1
cd "$REPO_ROOT"
DEVICE_LABEL=connect-board-dev-device

case "${1:-}" in
    server)
        docker compose -f dev/compose.yaml up --build --detach --wait
        echo "Server: http://127.0.0.1:${CB_DEV_PORT:-8080}"
        ;;
    phone)
        # For a phone connected with adb. Its port 8080 leads to this computer, so the
        # server stays closed to the rest of the network.
        export CB_DEV_URL="http://127.0.0.1:${CB_DEV_PORT:-8080}"
        docker compose -f dev/compose.yaml up --build --detach --wait
        "${ADB:-adb}" reverse "tcp:${CB_DEV_PORT:-8080}" "tcp:${CB_DEV_PORT:-8080}"
        docker compose -f dev/compose.yaml exec -T server connectboard-invite
        ;;
    apk | release)
        # dev/.android keeps the signing keys, so a new build installs over the old one.
        mkdir -p dev/.android
        output="$DEV_DIR/.android"
        if command -v cygpath >/dev/null 2>&1; then
            output="$(cygpath -w "$output")"
        fi
        kind=test
        release=no
        app=connect-board-test.apk
        if [ "$1" = release ]; then
            kind=release
            release=yes
            app=connect-board.apk
        fi
        docker build -f mobile/android/Dockerfile --build-arg "CB_RELEASE=$release" -t "connect-board-android:$kind" .
        # No network, because the signing key is in there.
        docker run --rm --network none -v "$output:/out" "connect-board-android:$kind" bash /usr/local/bin/sign "$kind"
        echo "App: dev/.android/$app"
        ;;
    invite)
        docker compose -f dev/compose.yaml exec -T server connectboard-invite
        ;;
    app)
        name="${2:?usage: dev/run.sh app <name>}"
        if [[ ! "$name" =~ ^[a-z][a-z0-9-]{0,30}$ ]]; then
            echo "Use lowercase letters, digits and hyphens for the name." >&2
            exit 2
        fi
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
        # The volume is this person's device: it keeps their login key between runs.
        docker volume create --label "$DEVICE_LABEL" "connect-board-dev_device-$name" >/dev/null
        docker run --rm \
            --network connect-board-dev_default \
            -e DISPLAY="$display" \
            -v "connect-board-dev_device-$name:/root/.local/share/ConnectBoard" \
            -v "$x11:/tmp/.X11-unix" \
            -v "$attachments:/root/attachments:ro" \
            connect-board-app:dev
        ;;
    stop)
        docker compose -f dev/compose.yaml down
        ;;
    reset)
        docker compose -f dev/compose.yaml down --volumes
        docker volume ls --quiet --filter "label=$DEVICE_LABEL" | while read -r volume; do
            docker volume rm "$volume"
        done
        ;;
    *)
        echo "usage: dev/run.sh server | phone | invite | app <name> | apk | release | stop | reset" >&2
        exit 2
        ;;
esac
