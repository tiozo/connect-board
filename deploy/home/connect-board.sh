#!/usr/bin/env bash
# Runs Connect Board on the home server. deploy.sh installs it as "connect-board".
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")"
umask 077
secrets="${CB_SECRETS:-/etc/connect-board}"
stop() { echo "$1" >&2; exit 1; }
version() { cat version 2>/dev/null || true; }
compose() { CB_VERSION="${CB_VERSION:-$(version)}" docker compose "$@"; }
job() { compose run --rm --quiet-pull "$@"; }

case "${1:-}" in
    init)
        # Makes the passwords. Existing ones are never replaced.
        url="${2:?usage: connect-board init <https address> <version>}"
        image="connect-board-server:${3:?usage: connect-board init <https address> <version>}"
        [ ! -e "$secrets/server.env" ] || stop "The passwords exist already, so nothing was changed."
        admin="$(openssl rand -hex 32)"
        app="$(openssl rand -hex 32)"
        key="$(docker run --rm --network none "$image" age-keygen 2>/dev/null | grep '^AGE-SECRET-KEY-')"
        mkdir -p "$secrets"
        printf 'POSTGRES_PASSWORD=%s\nAPP_DB_PASSWORD=%s\n' "$admin" "$app" > "$secrets/database.env"
        printf 'CB_DATABASE_URL=postgresql://connectboard:%s@postgres:5432/connect_board\nBACKUP_KEY=%s\n' \
            "$admin" "$key" > "$secrets/admin.env"
        printf 'CB_DATABASE_URL=postgresql://connectboard_app:%s@postgres:5432/connect_board\nCB_CURSOR_SECRET=%s\nCB_PUBLIC_URL=%s\n' \
            "$app" "$(openssl rand -hex 32)" "$url" > "$secrets/server.env"
        ;;
    update)
        new="${2:?usage: connect-board update <version>}"
        old="$(version)"
        docker image inspect "connect-board-server:$new" >/dev/null 2>&1 || stop "There is no version $new on this machine."
        export CB_VERSION="$new"
        if [ -n "$old" ]; then
            job backup
        fi
        # Database changes must only add things, so the old version still works if the new one fails.
        job migrate
        # Posts that expired while the machine was off would make the health check fail.
        job cleanup
        if compose up --detach --wait --wait-timeout 120; then
            echo "$new" > version
            echo "Running version $new."
            exit 0
        fi
        compose logs --tail 20 server >&2
        [ -n "$old" ] || stop "Version $new does not work."
        export CB_VERSION="$old"
        compose up --detach --wait --wait-timeout 120
        stop "Version $new does not work, so version $old is running again."
        ;;
    start) compose up --detach --wait --wait-timeout 120 ;;
    stop) compose stop ;;
    invite) compose exec -T server connectboard-invite ;;
    cleanup) job cleanup ;;
    backup) job backup ;;
    test-restore) job backup connect-board-test-restore ;;
    backups) job backup ls -l /var/lib/connect-board/backups ;;
    restore)
        # Posts are not in a backup. Cleanup removes their leftover pictures within a day.
        file="${2:?usage: connect-board restore <file name>}"
        [ "$file" = "$(basename "$file")" ] || stop "Give only the file name, as shown by: connect-board backups"
        job backup test -f "/var/lib/connect-board/backups/$file" || stop "There is no backup with that name."
        compose stop server
        trap 'compose up --detach --wait --wait-timeout 120' EXIT
        job -e BACKUP_FILE="/var/lib/connect-board/backups/$file" backup connect-board-restore
        ;;
    status)
        echo "Version: $(version)"
        compose ps --format 'table {{.Service}}\t{{.Status}}'
        compose exec -T server bash -c "exec 3<>/dev/tcp/127.0.0.1/8080; printf 'GET /health HTTP/1.1\r\nHost:localhost\r\nConnection:close\r\n\r\n' >&3; tail -n 1 <&3 | sed 's/^/Health: /'; echo"
        ;;
    *)
        stop "usage: connect-board status | invite | start | stop | backup | backups | test-restore | restore <file> | cleanup | update <version>"
        ;;
esac
