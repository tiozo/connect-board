#!/usr/bin/env bash
# Puts everything Connect Board stores into one encrypted file that the TPM chip unlocks at startup.
# Run once, after setup-host.sh and before anything is installed: sudo bash encrypt-data.sh [size in GB]
#
# It protects the data if the disk is taken. If the whole machine is taken, it still unlocks itself.
#
# If the TPM cannot unlock it, the machine starts without Docker. Log in and type the recovery passphrase:
#   sudo systemd-tty-ask-password-agent --query
#   sudo systemctl start docker
set -euo pipefail

SIZE_GB="${1:-60}"
NAME=connectboard
IMAGE=/var/lib/connect-board-data.img
DATA=/srv/connect-board
SECRETS=/etc/connect-board
TPM_DEVICE="${TPM_DEVICE:-auto}"
stop() { echo "Stopped, nothing was changed: $1" >&2; exit 1; }
is_empty() { [ ! -e "$1" ] || [ -z "$(ls -A "$1")" ]; }

[ "$(id -u)" -eq 0 ] || stop "run this with sudo."
[[ "$SIZE_GB" =~ ^[1-9][0-9]{0,3}$ ]] || stop "the size must be a whole number of GB."
[ -f /etc/docker/daemon.json ] || stop "run setup-host.sh first."
[ ! -e "$IMAGE" ] && ! grep -qs "^$NAME " /etc/crypttab || stop "the encrypted file already exists."
is_empty "$DATA" && is_empty "$SECRETS" || stop "$DATA and $SECRETS must still be empty."
[ -z "$(docker volume ls -q)" ] && [ -z "$(docker ps -q)" ] || stop "Docker already has volumes or running containers."
[ "$TPM_DEVICE" != auto ] || [ "$(cat /sys/class/tpm/tpm0/tpm_version_major 2>/dev/null)" = 2 ] || stop "no TPM 2.0 chip was found."
free_gb="$(df --output=avail -BG /var/lib | tail -1 | tr -dc 0-9)"
[ "$free_gb" -ge $((SIZE_GB + ${SPARE_GB:-20})) ] || stop "only $free_gb GB is free."

echo "Choose a recovery passphrase of at least 12 characters. Save it in your password manager."
echo "Without it, the data is lost if the TPM chip stops unlocking it, for example after a BIOS change."
read -rsp "Recovery passphrase: " passphrase; echo
read -rsp "Again: " again; echo
[ "$passphrase" = "$again" ] || stop "the passphrases differ."
[ "${#passphrase}" -ge 12 ] || stop "the passphrase is too short."

echo "== Software"
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -yq --no-install-recommends systemd-cryptsetup cryptsetup-bin e2fsprogs \
    libtss2-esys-3.0.2-0t64 libtss2-mu-4.0.1-0t64 libtss2-rc0t64 libtss2-tcti-device0t64

echo "== Encrypted file ($SIZE_GB GB)"
# Until it is in crypttab, an unfinished file is only in the way.
undo() {
    systemd-cryptsetup detach "$NAME" 2>/dev/null || true
    rm -f "$IMAGE"
    echo "Failed. The unfinished encrypted file was removed." >&2
}
trap undo EXIT
install -m 0600 /dev/null "$IMAGE"
fallocate -l "${SIZE_GB}G" "$IMAGE"
printf %s "$passphrase" | cryptsetup luksFormat --batch-mode --type luks2 "$IMAGE" -
# PCR 7 ties the key to this machine and its Secure Boot setting.
enrolled="$(PASSWORD="$passphrase" systemd-cryptenroll --tpm2-device="$TPM_DEVICE" --tpm2-pcrs=7 "$IMAGE" 2>&1)" || { echo "$enrolled"; exit 1; }
unset passphrase again
echo "$enrolled"
if [ "$TPM_DEVICE" = auto ] && grep -q unenforced <<<"$enrolled"; then
    echo "This TPM does not measure the startup, so it would protect nothing." >&2
    exit 1
fi
# The TPM must be able to unlock it now, or it would not at startup either.
systemd-cryptsetup attach "$NAME" "$IMAGE" none "tpm2-device=$TPM_DEVICE,headless"
mkfs.ext4 -q -L connect-board "/dev/mapper/$NAME"

echo "== Startup"
# nofail: if the unlocking fails, the machine still starts, so SSH works. Docker then stays off.
echo "$NAME $IMAGE none luks,nofail,tpm2-device=$TPM_DEVICE" >> /etc/crypttab
trap - EXIT
mkdir -p "$DATA"
echo "/dev/mapper/$NAME $DATA ext4 defaults,noatime,nofail 0 2" >> /etc/fstab
systemctl daemon-reload
mount "$DATA"
# Docker's internal users must be able to pass through, but not look around.
chmod 0711 "$DATA"
install -d -o root -g root -m 0700 "$DATA/secrets"
rmdir "$SECRETS" 2>/dev/null || true
ln -sn "$DATA/secrets" "$SECRETS"

echo "== Docker"
systemctl stop docker.socket docker
sed -i "0,/{/s|{|{\n  \"data-root\": \"$DATA/docker\",|" /etc/docker/daemon.json
dockerd --validate --config-file /etc/docker/daemon.json
install -d /etc/systemd/system/docker.service.d
printf '[Unit]\nRequiresMountsFor=%s\n' "$DATA" > /etc/systemd/system/docker.service.d/encrypted-data.conf
systemctl daemon-reload
systemctl start docker

echo "== Swap"
# Memory written to the disk would not be encrypted. Masking stops systemd from finding it again.
while read -r device _; do
    case "$device" in /dev/*) systemctl mask "$(systemd-escape -p --suffix=swap "$device")" ;; esac
done < <(tail -n +2 /proc/swaps)
# systemd also finds swap partitions by itself at startup, whatever fstab says.
mkdir -p /etc/systemd/system-generators
ln -sfn /dev/null /etc/systemd/system-generators/systemd-gpt-auto-generator
swapoff -a
sed -i -E 's|^([^#].*[[:space:]]swap[[:space:]].*)$|# Off, because it is not encrypted: \1|' /etc/fstab

echo
echo "Done. Restart once, then check: findmnt $DATA; sudo docker info --format '{{.DockerRootDir}}'"
