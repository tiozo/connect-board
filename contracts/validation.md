# API contract validation — Step 2

Date: 2026-12-17
Branch/HEAD at validation: `feat/mobile-validation` / `e0505f1`
Contract: `contracts/api.yaml` (OpenAPI 3.0.3, `info.version: 0.1.0`, `/v1` paths)

This is a design-time contract check only. It does not test runtime authorization or
implementation behavior; those tests belong to Steps 4–7. No backend, mobile source,
database, deployment, or existing test files were changed. The pre-existing unstaged
change to `tests/mobile/smoke.cpp` was left untouched.

## Validation commands and results

Tool: Redocly CLI `2.94.0` via transient `npx` (no dependency files added).

### Syntax, references, and examples

```sh
npx --yes @redocly/cli@2.94.0 lint --extends recommended contracts/api.yaml
```

Result: **valid** — 0 errors, 1 warning (`info-license`, because the repository does not
declare a license for the API description). The `recommended` ruleset includes
`no-unresolved-refs` and `no-invalid-media-type-examples`; the latter was exercised
during authoring when invalid nullable media examples were reported and then corrected.
All remaining examples passed schema validation.

To confirm a clean result without the unrelated license-metadata warning:

```sh
npx --yes @redocly/cli@2.94.0 lint --extends recommended --skip-rule info-license contracts/api.yaml
```

Result: **valid** — `Woohoo! Your API description is valid.` with 0 errors and 0 warnings.

This checks YAML/OpenAPI structure, `$ref` resolution, operation/parameter/schema validity,
and response/request examples against their schemas. Binary media response schemas
(`image/jpeg`, `image/png`, `image/gif`) intentionally contain no body examples because
the contract carries binary streams; the multipart request example is a valid note-only
send.

### Required example coverage

| Scenario | Location in `contracts/api.yaml` | Result |
|---|---|---|
| Successful send | `POST /v1/posts` → `201` example `successfulSend` | Validates as `Post`, including GIF metadata and API-relative preview/media paths |
| Identical retry | `POST /v1/posts` → `200` example `identicalRetry` | Validates as `Post`; `Idempotency-Replayed: true`, same post ID and content |
| Conflicting retry | `POST /v1/posts` → `409` example `conflictingRetry` | Validates as `Error`, code `idempotency_conflict`, echoes the sender-scoped key |
| Invalid media | `POST /v1/posts` → `422` example `invalidMedia` | Validates as `Error`, code `invalid_media` |
| Lost friendship | `POST /v1/posts` → `403` example `lostFriendship` | Validates as `Error`, code `friendship_required` |
| Inaccessible content | Shared `PostNotFound` response example `inaccessibleOrNonexistent` | Validates as `Error`, code `post_not_found`; same response is referenced by detail, preview, media, hide, and retract |

Additional validated examples cover account bootstrap, invitation creation/list/preview/
acceptance, friendship and block lists, a received first/last page with cursor and `null`,
sent previews, and full post detail. Error examples cover validation, authentication,
rate limiting, blocked pairs, duplicate friendship, self-invite, self-block, missing
account, unavailable/canceled invitations, oversized/unsupported media, invalid cursors,
and inaccessible resources.

## Access matrix review (Alice sends to Bob)

Alice (`1111…`) is the sender, Bob (`2222…`) is the recipient, and Carol (`3333…`) is a
third account who may be friends with both. The contract requires the following outcomes.
The same generic `PostNotFound` (`404 post_not_found`) body is used for every nonexistent
or inaccessible post resource; the reason is never distinguished in the response.

| Scenario / action | Alice (sender) | Bob (recipient) | Carol (other account) |
|---|---|---|---|
| After successful send | Sees post in `GET /v1/posts/sent` | Sees post in `GET /v1/posts/received` | Neither list contains it |
| Detail, preview, full media | `200` while accessible | `200` while accessible | Shared `404` |
| Bob calls `hide` | Not affected; still sees Sent, detail, preview, media | `204`; post disappears from Received list, detail, preview, media | Shared `404`; cannot hide |
| After Bob hides | Remains in Sent and remains accessible | Received list excludes it; detail/preview/media `404` | Shared `404` |
| Alice calls `retract` | `204`; post removed for both | No longer sees it; detail/preview/media `404` | Shared `404` |
| After retraction | Sent excludes it; detail/preview/media `404` | Received excludes it; detail/preview/media `404` | Shared `404` |
| Either party blocks the other | Block ends friendship; Sent/detail/preview/media are suppressed (`404`); no future sends or invitations | Same suppression in both directions (`404`); no future sends or invitations | Unaffected, but still cannot access the post (`404`) |
| After unblock | Friendship is not restored; prior posts become eligible again except hidden, retracted, or deleted posts | Same; Bob's prior hide remains effective | Still cannot access |
| Unfriend (without block) | Future sends return `403 friendship_required` | Same | Still cannot access |
| Account deletion of Alice or Bob | Access revoked immediately; associated posts removed from both views; media purged within 24 hours | Same immediate removal | Shared `404` |

Other reviewed contract constraints:

- **Hiding is not deletion:** only Bob's access is removed. Alice's access remains, and
  media is not purged.
- **Retraction and blocking deny both parties, including previews and full media:** all
  post resource endpoints share the same `PostNotFound` response and repeat authorization
  on every request.
- **No public storage paths:** responses expose only API-relative `previewPath` and
  `mediaPath` values matching `/v1/posts/{postId}/preview` and `/v1/posts/{postId}/media`;
  preview and media endpoints proxy content and define `Cache-Control: private, no-store`.
  Object-storage bucket names, keys, signed URLs, and storage redirects are prohibited.
- **Invitations:** preview returns the inviter's display identity without consuming the
  code; acceptance is atomic and single-use (one concurrent winner, later attempts get
  `410 invitation_unavailable`). Self-invite (`422 self_invite`), blocked pairs
  (`403 blocked`), duplicate friendship (`409 already_friends`), cancellation by the
  inviter, and 24-hour expiry are defined.
- **Send validation and retry:** the multipart schema requires `recipientId` plus at least
  one of `note` or `attachment`; a present note must contain a non-whitespace character
  and be at most 2,000 Unicode code points. An attachment is limited to JPEG, PNG, or
  animated GIF (at least two frames) up to 10 MiB, with `413`/`415`/`422` responses for
  oversized, unsupported, and invalid media. `Idempotency-Key` is sender-scoped; an
  identical replay returns the original post with `200` and `Idempotency-Replayed: true`,
  while changed content under the same key returns `409 idempotency_conflict`.
- **Caller identity:** every operation uses bearer authentication and derives the caller
  from the verified provider token; no request body or path supplies a sender/actor ID.
  `GET /v1/me` bootstraps the single account mapping per `(issuer, subject)` and requires
  a verified email; sign-out is described as provider sign-out plus local private-data
  clearing, with no API refresh session stored. `DELETE /v1/me` revokes API access
  immediately and schedules media purge within 24 hours; `401` covers deleted-account
  tokens.
- **Lists and pagination:** received and sent pages default to 24 previews (maximum 50),
  ordered by `(createdAt DESC, id DESC)`, with opaque cursors bound to the list; invalid
  or cross-list cursors return `400 invalid_cursor`. Hidden-by-recipient posts remain in
  Sent, while retracted, deleted, and block-suppressed posts are excluded from both.

## Not covered here

- Runtime enforcement, concurrency, media decoding, cleanup jobs, and database tests
  (Steps 3–7).
- Mobile UI states (`preview`, `pending`, `success`, `retry`) and Android validation
  (Steps 1 and 8; Step 1 device gate remains open per the plan).
