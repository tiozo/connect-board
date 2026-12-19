# Home server

```
Friend's phone --https--> Tailscale Funnel --> this machine: server --> PostgreSQL
```

Only the server can be reached, and only from the machine itself. Neither it nor the database can
connect to the internet. Everything that is stored sits in one encrypted file.

## Set up a machine once

Needs Debian 13 without a desktop, a user with `sudo`, an SSH key and a TPM 2.0 chip. On the server:

```sh
sudo bash setup-host.sh <user>     # updates, firewall, key-only SSH, Docker
sudo bash encrypt-data.sh          # encrypted storage: write down the recovery passphrase
sudo bash setup-tailscale.sh
sudo tailscale up --hostname=board --accept-dns=false
```

Turn off key expiry for the machine in Tailscale's admin page. Then, on your own computer:

```sh
bash deploy/home/deploy.sh <user@server> https://<machine>.<tailnet>.ts.net
```

The address can be given only once. Each device signs it, so after a change everyone has to enter the
new address and sign in again.

**Copy the `BACKUP_KEY` line from `/etc/connect-board/admin.env` into a password manager.** Without it,
no backup can be opened.

## Open it to the internet

```sh
sudo tailscale funnel --bg 8080      # on
sudo tailscale funnel reset          # off
```

## Everyday commands

| Command, on the server | What it does |
|---|---|
| `sudo connect-board status` | Shows what is running and whether it is healthy |
| `sudo connect-board invite` | Prints an invite link for a first person |
| `sudo connect-board backup` | Makes a backup now |
| `sudo connect-board backups` | Lists backups |
| `sudo connect-board test-restore` | Proves that the newest backup works |
| `sudo connect-board restore <file>` | Replaces accounts and friendships with a backup |
| `sudo connect-board stop`, `start` | Stops or starts everything |

Run `deploy.sh <user@server>` again to install the version you have checked out. It makes a backup
first, and goes back to the old version if the new one isn't healthy. Database files may therefore only
add things the old version can ignore.

## What runs by itself

| When | What |
|---|---|
| Every 15 minutes | Deletes expired posts, finished invitations and leftover files |
| Every night at 3:30 | Backup of accounts, friendships, blocks and public keys. Kept for 7 days |
| Sundays at 4:30 | Restores the newest backup into a temporary database to prove it works |
| Daily | Debian and Tailscale updates. Restart the machine yourself when one asks for it |

`systemctl --failed` shows a job that went wrong. `/health` answers `ok` when the database works, posts
are being deleted on time and at least 2 GB of disk is free.

Backups are on the same disk as the data, so they don't survive a broken disk.

## Test

`bash tests/integration/home/run.sh` rehearses the installation, a failed update, a backup and a
restore on your own computer.
