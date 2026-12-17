# Server integration checks (Steps 4-7)

Implementation: Qt 6.8 HTTP server (`Qt6::HttpServer`) with QtGui image processing, libpq/PostgreSQL, and OpenSSL JWT verification.
Verified database: PostgreSQL 16.15 on x86_64-pc-linux-musl (Alpine 15.2.0), via `postgres:16-alpine`.
Verification date: 2026-12-17.

## Reproduce

From the repository root:

```sh
bash tests/integration/server/run.sh
```

On Windows with Git Bash:

```powershell
& "C:\Program Files\Git\bin\bash.exe" "tests/integration/server/run.sh"
```

The script creates a disposable PostgreSQL network/container, applies `server/db/001_initial.sql`, builds the server test image from `tests/integration/server/Dockerfile`, runs `ctest`, and removes the disposable container and network on exit.

The server binary requires `CB_DATABASE_URL`, `CB_AUTH_ISSUER`, `CB_AUTH_AUDIENCE`, `CB_AUTH_PUBLIC_KEY_FILE` or `CB_AUTH_PUBLIC_KEY_PEM`, `CB_CURSOR_SECRET` (at least 16 bytes), and `CB_MEDIA_ROOT`.

## Covered behavior

- Bearer JWT verification: RS256 signature, issuer, audience (including array audience), expiry, verified email, missing/malformed claims, and tampered signatures.
- Account bootstrap through `GET /v1/me`, idempotent identity mapping, rejection of deleted-account tokens without recreating provider identity, and `DELETE /v1/me` deletion with invitation cancellation, friendship removal, post hiding, and media purge scheduling.
- Invitation creation, code format/redisplay, exact 24-hour expiry, non-consuming preview, acceptance, single-use rejection, cancellation, ownership checks, accepted-invitation cancellation rejection, self-invite rejection, and duplicate-friendship rejection.
- Two connections exercised the production `acceptInvitation` handler: PostgreSQL confirmed blocking before expiry, the holder released after expiry, and the handler returned `410 invitation_unavailable` without consuming the invitation or creating a friendship.
- Friendship listing/removal, directional block listing/creation/removal, idempotent blocks, self-block rejection, unknown-account handling, friendship termination on block, and suppressed blocked reads.
- Two-connection removal during send: `lockAndAuthorizeSend` locks friendship/account rows in the publication transaction; concurrent unfriend waits until the send commits, and subsequent publication authorization fails after removal.
- Multipart note delivery with sender-derived identity, Unicode note validation (2,000 code points), 160-code-point preview truncation, and shared `post_not_found` for third accounts or nonexistent posts.
- Idempotency: identical retry returns `200` with original post, `Location`, and `Idempotency-Replayed: true`; changed recipient or note returns `409 idempotency_conflict` with `idempotencyKey`; sender-scoped key reuse is accepted.
- Feed queries: received/sent newest-first `(createdAt DESC, id DESC)`, default 24/max 50 limits, HMAC-signed cursors bound to list and account, tamper/wrong-list/wrong-account rejection, and new-post insertion during pagination with no duplicates or skipped older posts.
- Private media: JPEG/PNG re-encoding with metadata stripping, animated GIF validation and metadata stripping, still JPEG previews, content-type/format/size/frame/decode-dimension limits, malformed-file rejection, storage failure without visible partial posts, authorized preview/media proxying with no storage details, and `private, no-store`/`nosniff` headers.
- Stored sizes: stills fit 2048 px and previews 480 px, rotation is kept, screenshots stay PNG, and large opaque PNGs become JPEG.
- Sending limits: posts and bytes per 24 hours, retries and retracted posts, and parallel sends.
- Expiry: access ends at 24 hours, cleanup removes the post, records and files, and one stuck file does not hold up the rest.
- Lifecycle: recipient hide (204 idempotent, sender/third 404), sender retract (204 idempotent, purge job scheduling, record retention), blocked reads, and cleanup purging retracted/deleted media plus stale abandoned uploads and aged orphan files.
- Race of account deletion with media send, verified to leave deleted accounts inaccessible, no visible posts, and all associated live media purged by cleanup.

## Outcome

`ctest` result: 1/1 test target passed (`server-identity-relationships`, 10 test cases, 0 failures).
