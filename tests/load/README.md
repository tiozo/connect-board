# T10 staging load harness (k6)

Run `tests/load/k6_notes.js` from a second client host against an **isolated staging HTTPS origin**. This harness does not deploy staging, seed data, create accounts, issue tokens, or clean up staging. It is not for production or for a production-like shared environment. Do not attach tokens, user files, or private payloads to reports.

## Guardrails built into the harness

- `BASE_URL` must be an `https://` origin with no path, credentials, query, or fragment. The documentation placeholder `api.connect-board.example` is rejected.
- `CONFIRM_STAGING` must exactly match the `BASE_URL` hostname (case-insensitive). This is a deliberate second confirmation of the target.
- Exactly **50 distinct** accounts are required in the ring. Each account must have a valid UUID `accountId` and non-empty bearer `token`; duplicate account IDs or tokens abort preflight.
- Logins and tokens are never logged. Keep `users.json` outside the repository and readable only by the load operator.
- `SMALL_JPEG` and `HEAVY_GIF` are required. Missing files, unreadable files, files over 10 MiB, or wrong magic bytes abort before any VU starts. The server still validates decodability and the GIF frame count during preflight.
- Preflight sends staging requests before load. A failed preflight prevents the ramp. Redirects are disabled. Content, metadata, header, ordering, duplicate ID or response shape errors abort the workload.
- No PNG fixture or oversized-attachment rejection is tested here; those contract/media cases belong to the media/server suites. This harness requires a valid JPEG and an animated GIF because the workload sends notes, JPEGs, and heavy GIFs.

## Inputs

Prepare outside the repository:

1. A JSON array of exactly 50 test accounts, for example:

   ```json
   [
     { "accountId": "11111111-1111-4111-8111-111111111111", "token": "<session-token-1>" },
     { "accountId": "22222222-2222-4222-8222-222222222222", "token": "<session-token-2>" }
   ]
   ```

   `USERS_FILE` takes precedence over `USERS_JSON`. `USERS_JSON` is supported for an already-protected environment, but a file is safer for shell history.

2. **50-user ring friendships:** ring account `i` must be mutually connected to ring account `(i + 1) mod 50` (account 49 is connected to account 0). Preflight calls `GET /v1/me` and `GET /v1/friends` for every account and aborts if any identity or ring link is missing.

3. **Sending limit:** the workload sends far more than the default 100 posts and 200 MiB per account. On the staging server used for this test, set `CB_REQUEST_LIMITS=off` and set `CB_DAILY_POST_LIMIT` and `CB_DAILY_MEDIA_BYTES` high enough, then restore the defaults.

4. **Seeded walls:** seed at least 1,000 received posts per ring account externally. Posts disappear after 24 hours, so seed them shortly before the run. Preflight walks at least 20 pages per account with `limit=50`, verifying distinct UUIDs and non-increasing timestamps. Public timestamps omit microseconds, so the server integration suite checks exact tie ordering. Setup timeout is 20 minutes.

5. Fixtures:

   - `SMALL_JPEG`: a valid JPEG image, at most 10 MiB.
   - `HEAVY_GIF`: a valid animated GIF with at least two frames, representative of the heavy GIF workload, at most 10 MiB.

6. `k6` installed on the second host, with the standard `k6/execution` module and `http.expectedStatuses` (use a current k6 release).

## Run

```sh
mkdir -p results
k6 run \
  -e BASE_URL=https://staging-api.example.com \
  -e CONFIRM_STAGING=staging-api.example.com \
  -e USERS_FILE=/secure/path/users.json \
  -e SMALL_JPEG=fixtures/sample.jpg \
  -e HEAVY_GIF=fixtures/heavy.gif \
  --out json=results/k6-t10-raw.json \
  --summary-export=results/k6-t10-summary.json \
  tests/load/k6_notes.js
```

Replace the example hostname only with the approved isolated staging origin. Use `USERS_JSON` instead of `USERS_FILE` only if the host environment protects command lines and logs.

The raw JSON output is the time series. Endpoint timings are also recorded as separate metrics with per-endpoint request counters:

| Endpoint | Duration trend | Request counter |
|---|---|---|
| Received first page (`limit=24`) | `received_first_page_duration` | `received_first_page_requests` |
| Sent first page (`limit=24`) | `sent_first_page_duration` | `sent_first_page_requests` |
| Older received page (`cursor`) | `older_page_duration` | `older_page_requests` |
| Note-only send | `note_publish_duration` | `note_publish_requests` |
| JPEG send | `jpeg_publish_duration` | `jpeg_publish_requests` |
| GIF send | `gif_publish_duration` | `gif_publish_requests` |
| Recipient post detail | `post_detail_duration` | `post_detail_requests` |
| Recipient preview | `preview_duration` | `preview_requests` |
| Recipient full media | `media_duration` | `media_requests` |

Filter raw samples by `scenario=t10_staging_load` to exclude setup requests. Inspect the full 30-minute plateau separately. URL and request-name tags are omitted to avoid logging cursors.

## Preflight checks

Before the load stages begin, `setup()`:

1. Enforces the target, account, ring, and fixture guardrails above.
2. Verifies every ring account's `/v1/me` ID and next-account friendship.
3. Verifies at least 1,000 seeded received posts on every ring account's wall using real cursors and ordering checks.
4. Sends one valid post of each workload type from ring account 0 to ring account 1: note-only, JPEG plus note, and animated GIF plus note. Each send is retried once with the same `Idempotency-Key`.
5. For each preflight send, checks `201` and `Location`/`Idempotency-Replayed: false`, retry `200` with the same post ID and `Idempotency-Replayed: true`, full note/metadata, recipient detail, received first-page appearance exactly once, preview/full-media content type, JPEG/GIF magic bytes, `private, no-store`/`nosniff` headers, and that media bytes match `sizeBytes`.
6. Checks that a third ring account receives `404 post_not_found` for detail, preview, and full media of those posts.

Preflight writes synthetic posts to staging. Use disposable staging test accounts and remove run-owned data only after preserving sanitized evidence.

## Workload checks

- Scenario: `ramping-vus`, **2 minutes ramp to 50 VUs, 30 minutes at 50 VUs, 1 minute ramp down** (`t10_staging_load`). Do not report a shortened run as T10 acceptance.
- Each VU maps to ring index `(VU - 1) % 50` and sends to the next ring account.
- Each iteration reads `GET /v1/posts/received?limit=24`, validates page shape, UUIDs, non-increasing timestamps, preview fields and `nextCursor`.
- Every fourth iteration also reads and validates the sent first page.
- The send mix is a deterministic 10-iteration cycle: 6 note-only sends, 3 JPEG+note sends, and 1 animated GIF+note send. Binary uploads use `http.file()` with the fixture `ArrayBuffer` opened in binary mode, so bytes are not converted through text.
- Every send uses a fresh idempotency key and checks `201`, `Location`, `Idempotency-Replayed: false`, sender/recipient, full note, timestamps, media metadata, and paths.
- Every send is verified from the recipient side with `GET /v1/posts/{id}`, then preview and full-media fetches for attachment posts.
- When the received first page has a cursor, the harness fetches the next older page after the send and verifies it is older than the first-page boundary, has no duplicate IDs from the first page, and remains ordered. This exercises pagination during concurrent inserts.
- Each VU sleeps one second between iterations.

## Acceptance thresholds and manual gates

The script enforces these k6 thresholds:

- `received_first_page_duration` and `sent_first_page_duration`: each p95 < 400 ms.
- `note_publish_duration`: p95 < 700 ms.
- `http_req_failed`: rate < 1% (unexpected request failures).
- `correctness_failures`: count < 1 (zero correctness failures; any semantic/content/ordering failure also aborts the run immediately).

`assertion_failures` must be zero, including status assertions. All nine endpoint counters must be positive. Reject incomplete runs, missing samples or a shortened plateau regardless of exit status.

The harness does **not** measure node memory, pod restarts, cleanup timing, or Android rendering. Capture these separately for T10: node memory below 80%, zero server restarts, no unintended traffic or data exposure, and first visible previews within 2 seconds on the reference Android device at 10 Mbps/80 ms RTT. Stop the run and preserve sanitized evidence if you observe unintended traffic, data exposure, or instability.
