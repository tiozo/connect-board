#!/usr/bin/env bash
# Builds the version that is checked out here and installs it on the home server.
# Run on your own computer: bash deploy/home/deploy.sh <user@server> [https address, first time only]
set -euo pipefail
export MSYS_NO_PATHCONV=1

host="${1:?usage: deploy.sh <user@server> [https address, first time only]}"
url="${2:-}"
[[ "$url" =~ ^(https://[a-z0-9.-]+)?$ ]] || { echo "The address must look like https://name.example" >&2; exit 2; }
cd "$(dirname "$0")/../.."
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "Commit your changes first, so each version can be found again." >&2; exit 1; }
version="$(git rev-parse --short=12 HEAD)"
read -ra ssh <<< "${CB_SSH:-ssh}"
remote() { "${ssh[@]}" "$host" "$@"; }

docker build -f deploy/Dockerfile -t "connect-board-server:$version" .
echo "Sending version $version"
docker save "connect-board-server:$version" | gzip -1 | remote 'sudo docker load'
# Sends exactly the committed files. Git on Windows would otherwise change their line endings.
git -c core.autocrlf=false archive --format=tar HEAD:deploy/home | remote 'sudo bash -euc "
    rm -rf /opt/connect-board.new
    install -d -m 0755 /opt/connect-board /opt/connect-board.new
    tar -x --no-same-owner -C /opt/connect-board.new
    chmod -R u=rwX,go=rX /opt/connect-board.new
    chmod 0755 /opt/connect-board.new/*.sh
    cp -a /opt/connect-board.new/. /opt/connect-board/
    rm -rf /opt/connect-board.new
    ln -sfn /opt/connect-board/connect-board.sh /usr/local/bin/connect-board
    cp /opt/connect-board/systemd/* /etc/systemd/system/
    systemctl daemon-reload"'
if [ -n "$url" ]; then
    remote "sudo connect-board init $url $version"
fi
remote "sudo connect-board update $version"
if remote "sudo docker exec connect-board-server-1 timeout 5 bash -c 'exec 3<>/dev/tcp/1.1.1.1/443'" 2>/dev/null; then
    echo "The server can connect to the internet. Run setup-host.sh again to repair the firewall." >&2
    exit 1
fi
remote 'sudo systemctl enable --now connect-board-cleanup.timer connect-board-backup.timer connect-board-test-restore.timer'
