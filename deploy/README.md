# Connect Board staging and recovery runbook (Steps 10-12)

> **The real server is the home server: see [home/README.md](home/README.md).** The Kubernetes steps
> below are kept for learning. They still use one database login for everything.

This directory contains the K3s manifests, server image build, backup/restore scripts, and operational checklist. Staging deployment, HTTPS verification, load testing from a second machine, encrypted-at-rest confirmation, restore rehearsal, and pilot release are environment gates that require the target K3s cluster.

## Build and load the image

```sh
docker build -f deploy/Dockerfile -t connect-board-server:staging .
```

For a local K3s cluster, import the image directly:

```sh
docker save connect-board-server:staging | k3s ctr images import -
```

For a registry, push `connect-board-server:staging` and update `deploy/k8s/kustomization.yaml`.

The image contains `connectboard-server`, `connectboard-cleanup`, `connectboard-migrate`, `connectboard-invite`, `connect-board-backup`, `connect-board-restore`, and `connect-board-test-restore`. The server runs as UID 10001 with media under `/var/lib/connect-board/media`.

Optional server settings: `CB_DAILY_POST_LIMIT` (default 100) and `CB_DAILY_MEDIA_BYTES` (default 209715200) set how much one account may send in any 24 hours.

## Request limits

Beyond these, the server answers `429` with `Retry-After`. Counts are kept in memory, so addresses are never stored and a restart clears them.

| What | Limit |
|---|---|
| Joining | 10 an hour per address |
| Signing in | 30 in 10 minutes per address |
| Login challenges | 40 in 10 minutes per address |
| Invite codes | 10 in 24 hours per account |
| All requests | 300 a minute per account, 1,200 a minute per address |

Behind a proxy or tunnel, set `CB_TRUSTED_PROXIES` to the proxy's address or network, such as `127.0.0.1,172.16.0.0/12`. The server then takes the visitor's address from `X-Forwarded-For`. Without it, everyone behind the proxy shares the per-address limits. Never list a network that visitors can connect from directly.

`CB_REQUEST_LIMITS=off` turns these limits off for a load test. Don't use it on a public server.

## Post lifetime

Posts exist for 24 hours. The server refuses them from that moment, and the `connect-board-cleanup` CronJob deletes the post, its records and its files within the next 15 minutes. `connect-board-orphan-files` runs daily and also removes files that nothing refers to. Backups leave out posts, media and purge jobs. Don't take snapshots of the PostgreSQL or media volumes, because those would keep posts for longer.

## Create secrets and deploy

```sh
kubectl create namespace connect-board
kubectl -n connect-board create secret generic connect-board-db \
  --from-literal=POSTGRES_USER=connectboard \
  --from-literal=POSTGRES_PASSWORD='<strong-password>' \
  --from-literal=POSTGRES_DB=connect_board
kubectl -n connect-board create secret generic connect-board-server \
  --from-literal=CB_DATABASE_URL='postgresql://connectboard:<strong-password>@postgres:5432/connect_board' \
  --from-literal=CB_PUBLIC_URL='https://api.connect-board.example' \
  --from-literal=CB_CURSOR_SECRET='<at-least-16-random-bytes>'
kubectl -n connect-board create secret generic connect-board-backup-key \
  --from-literal=backup-key='<AGE-SECRET-KEY line from age-keygen>'
kubectl create secret tls connect-board-tls -n connect-board \
  --cert='<fullchain.pem>' --key='<privkey.pem>'
```

Update the placeholder host `api.connect-board.example` in `deploy/k8s/server.yaml` before applying. `CB_PUBLIC_URL` must be the address people enter in the app, because each device signs it. After a change, people enter the new address and sign in with the same device. Keep the database password, backup key, and TLS key out of version control and logs.

```sh
kubectl apply -k deploy/k8s
kubectl -n connect-board wait --for=condition=complete job/connect-board-migrate --timeout=120s
kubectl -n connect-board rollout status deployment/connect-board-server
```

Make the first invite link and paste it into the app. It works once, within 24 hours:

```sh
kubectl -n connect-board exec deployment/connect-board-server -- connectboard-invite
```

Everyone else joins with a link or QR code from a friend. `GET /join` is the page that opens when they tap the link; the code after `#` never reaches the server.

## Staging verification checklist

- HTTPS: confirm HTTP redirects to HTTPS and the TLS certificate matches the staging hostname.
- Media proxy: send a note-only post and a JPEG/PNG/animated GIF post, then retrieve `/v1/posts/{id}/preview` and `/v1/posts/{id}/media` with the recipient token; verify JPEG preview, content type, animation, and that a third account receives the shared `post_not_found` body.
- Logs: run `kubectl -n connect-board logs deployment/connect-board-server` and job logs; confirm no bearer tokens, note text, post bodies, credentials, storage keys, or public signed URLs are logged. The server only logs startup/error status without request content.
- Load: run `tests/load/k6_notes.js` from a second client machine following `tests/load/README.md` (50 accounts, 10 MiB attachment, heavy GIF, pagination during concurrent inserts, cleanup timing).
- Encryption at rest: confirm the K3s storage class/volume backing PostgreSQL, media, backups, and any snapshot copy encrypts data at rest; record the volume/encryption evidence in the release ticket.
- Backups: confirm the daily backup CronJob writes encrypted `.dump.age` files and that backup access is limited to the backup secret/PVC.

## Recovery rehearsal (Step 11)

Run against a fresh PostgreSQL database/volume, never over the live staging database:

```sh
kubectl -n connect-board get pods
kubectl -n connect-board exec deployment/connect-board-server -- \
  /usr/local/bin/connect-board-backup
kubectl -n connect-board cp connect-board-backups-<pod>:/var/backups/connect-board ./backup-export
```

Restore into a fresh PostgreSQL instance:

```sh
kubectl -n connect-board run postgres-restore --rm -it --restart=Never \
  --image=postgres:17-alpine --env='POSTGRES_PASSWORD=<restore-password>' -- \
  psql --version
# Copy the encrypted dump and the backup key into a restore pod or local tools container, then:
CB_DATABASE_URL='postgresql://connectboard:<restore-password>@<fresh-pg-host>:5432/connect_board' \
BACKUP_FILE='./backup-export/connect-board-<stamp>.dump.age' \
BACKUP_KEY='<AGE-SECRET-KEY line>' \
deploy/scripts/restore.sh
```

After restore, point a separately built API at the restored database and an empty media volume, then verify:

- Account, friendship and block counts match expectations.
- `posts`, `media`, `media_purge_jobs` and `invitations` are empty. Live posts are lost in a restore by design.
- Deleted accounts remain inaccessible, and a new post with a picture can be sent and read.
- Start with an empty media volume.

Record the backup timestamp, restored database version, API image tag, and any mismatches.

## Secret rotation

- Logins: nothing to rotate. The server holds only public keys. `DELETE FROM sessions` signs everyone out, and their apps sign in again by themselves.
- Cursor secret: rotate `CB_CURSOR_SECRET`; existing cursors become invalid and clients restart pagination from the first page.
- Backup key: create a new key version, update `connect-board-backup-key`, run a new encrypted backup, and verify restore with the new key before retiring the old key.
- Database password: rotate `connect-board-db` and `CB_DATABASE_URL` together, restart PostgreSQL and API pods, and verify health/media storage.
- Never log secret values during rotation; use `kubectl create secret ... --dry-run=client -o yaml | kubectl apply -f -` or equivalent.

## Rollback procedure

1. Keep the previous image tag; if a release fails, run `kubectl -n connect-board rollout undo deployment/connect-board-server` (or patch the image tag back).
2. Scale API to zero before restoring the database if schema/data rollback is required; restore the last verified encrypted backup into a fresh PostgreSQL volume using `deploy/scripts/restore.sh`.
3. Empty the media volume before scaling the API back up. Backups contain no posts, so the old files have no owner.
4. Record the incident, backup timestamp, restored image tag, and verification results.

## Load test handoff

`tests/load/README.md` documents the k6 scenarios and required fixture/token inputs. It must be executed from a second client machine against staging before the pilot release; this repository environment has no K3s cluster or physical Android device, so those gates remain open until run by the release owner.
