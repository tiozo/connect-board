#!/usr/bin/env bash
# Installs Tailscale on the home server from Tailscale's own Debian packages.
# It does not join an account or open anything to the internet.
# Run as root: sudo bash setup-tailscale.sh
set -euo pipefail

[ "$(id -u)" = 0 ] || { echo "Run this with sudo." >&2; exit 1; }
. /etc/os-release
[ "$ID:$VERSION_CODENAME" = debian:trixie ] || { echo "This needs Debian 13." >&2; exit 1; }

key=/usr/share/keyrings/tailscale-archive-keyring.gpg
url=https://pkgs.tailscale.com/stable/debian

export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq curl ca-certificates >/dev/null

temp=$(mktemp)
trap 'rm -f "$temp"' EXIT
curl -fsSL "$url/trixie.noarmor.gpg" -o "$temp"
install -m 0644 "$temp" "$key"
echo "deb [signed-by=$key] $url trixie main" > /etc/apt/sources.list.d/tailscale.list

# Only the Tailscale packages may come from there.
cat > /etc/apt/preferences.d/tailscale <<'PIN'
Package: *
Pin: origin pkgs.tailscale.com
Pin-Priority: -1

Package: tailscale tailscale-archive-keyring
Pin: origin pkgs.tailscale.com
Pin-Priority: 500
PIN

# Update it automatically, like the Debian security fixes.
cat > /etc/apt/apt.conf.d/52connect-board-tailscale <<'CONF'
Unattended-Upgrade::Origins-Pattern { "site=pkgs.tailscale.com"; };
CONF

apt-get update -qq
apt-get install -y -qq tailscale >/dev/null
systemctl enable --now tailscaled
tailscale version | head -1
