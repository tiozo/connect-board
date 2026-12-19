#!/usr/bin/env bash
# Prepares a fresh Debian 13 machine for Connect Board, giving each part only the access it needs.
# Run it once as: sudo bash setup-host.sh <your username>. Running it again is safe.
set -euo pipefail

ADMIN="${1:?usage: sudo bash setup-host.sh <your username>}"
stop() { echo "Stopped, nothing was changed: $1" >&2; exit 1; }

# Everything is checked first, because the SSH step would lock out someone without a key.
[ "$(id -u)" -eq 0 ] || stop "run this with sudo."
. /etc/os-release
[ "${ID:-}" = debian ] && [ "${VERSION_ID:-}" = 13 ] || stop "this is for Debian 13."
[[ "$ADMIN" =~ ^[a-z][a-z0-9_-]*$ ]] && [ "$ADMIN" != root ] && id "$ADMIN" >/dev/null 2>&1 \
    || stop "'$ADMIN' must be an existing user other than root."
id -nG "$ADMIN" | grep -qw sudo || stop "$ADMIN is not in the sudo group."
keys="$(getent passwd "$ADMIN" | cut -d: -f6)/.ssh/authorized_keys"
ssh-keygen -lf "$keys" >/dev/null 2>&1 || stop "$ADMIN has no SSH key in $keys yet."

echo "== Software"
export DEBIAN_FRONTEND=noninteractive
# Settings come before Docker, so it never starts without them.
install -d -m 0755 /etc/docker
cat > /etc/docker/daemon.json <<'JSON'
{
  "userns-remap": "default",
  "no-new-privileges": true,
  "icc": false,
  "ip": "127.0.0.1",
  "default-network-opts": {
    "bridge": { "com.docker.network.bridge.host_binding_ipv4": "127.0.0.1" }
  },
  "default-address-pools": [{ "base": "172.30.0.0/16", "size": 24 }],
  "live-restore": true,
  "log-driver": "local",
  "log-opts": { "max-size": "10m", "max-file": "3" }
}
JSON
# Running this again must not move Docker out of the encrypted file made by encrypt-data.sh.
if grep -qs '^connectboard ' /etc/crypttab; then
    sed -i '0,/{/s|{|{\n  "data-root": "/srv/connect-board/docker",|' /etc/docker/daemon.json
fi
apt-get update -q
apt-get upgrade -yq
# Docker comes from Debian, so the automatic security updates below cover it too.
apt-get install -yq --no-install-recommends \
    openssh-server nftables unattended-upgrades ca-certificates docker.io docker-cli docker-compose

echo "== Automatic security updates"
cat > /etc/apt/apt.conf.d/20auto-upgrades <<'CONF'
APT::Periodic::Update-Package-Lists "1";
APT::Periodic::Unattended-Upgrade "1";
CONF
# No automatic restart: an encrypted disk may need its passphrase typed in.
echo 'Unattended-Upgrade::Automatic-Reboot "false";' > /etc/apt/apt.conf.d/52connect-board

echo "== Firewall"
cat > /etc/nftables.conf <<'NFT'
#!/usr/sbin/nft -f
# Only this table is replaced. "flush ruleset" would also delete Docker's own rules.
table inet connectboard
delete table inet connectboard
table inet connectboard {
    chain input {
        type filter hook input priority filter; policy drop;
        iifname "lo" accept
        ct state established,related accept
        ct state invalid drop
        meta l4proto { icmp, ipv6-icmp } accept
        udp sport 547 udp dport 546 accept comment "address from the router"
        iifname "tailscale0" tcp dport 22 accept comment "SSH over Tailscale"
        ip saddr 192.168.0.0/16 tcp dport 22 accept comment "SSH from home"
    }
    chain forward {
        type filter hook forward priority filter; policy accept;
        ip saddr 172.30.10.0/24 drop comment "the server may answer this machine, nothing else"
    }
}
NFT
nft -c -f /etc/nftables.conf
systemctl enable nftables
nft -f /etc/nftables.conf

echo "== Kernel"
cat > /etc/sysctl.d/60-connect-board.conf <<'CONF'
kernel.dmesg_restrict = 1
kernel.kptr_restrict = 2
kernel.yama.ptrace_scope = 1
net.ipv4.conf.all.accept_redirects = 0
net.ipv4.conf.default.accept_redirects = 0
net.ipv4.conf.all.send_redirects = 0
net.ipv6.conf.all.accept_redirects = 0
net.ipv6.conf.default.accept_redirects = 0
CONF
sysctl -q --system
# A laptop would otherwise go to sleep with its lid closed.
systemctl mask sleep.target suspend.target hibernate.target hybrid-sleep.target

echo "== Folders"
# Passwords and the backup key. Only root can look inside.
install -d -o root -g root -m 0700 /etc/connect-board
# Docker's internal users must be able to pass through, but not look around.
install -d -o root -g root -m 0711 /srv/connect-board

echo "== Docker"
# The docker group can become root without a password, so nobody is in it. Use "sudo docker".
if id -nG "$ADMIN" | grep -qw docker; then
    gpasswd -d "$ADMIN" docker
fi
dockerd --validate --config-file /etc/docker/daemon.json
systemctl enable docker
systemctl restart docker

echo "== SSH"
cat > /etc/ssh/sshd_config.d/10-connect-board.conf <<CONF
PermitRootLogin no
PasswordAuthentication no
KbdInteractiveAuthentication no
AllowUsers $ADMIN
MaxAuthTries 3
LoginGraceTime 30
X11Forwarding no
AllowAgentForwarding no
AllowTcpForwarding no
CONF
sshd -t
systemctl reload ssh

echo
echo "Done. Keep this window open, and check in a second one that you can still log in with SSH."
echo "Then restart once: sudo systemctl reboot"
