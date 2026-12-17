# Mobile desktop checks (Steps 8-9)

Build and run from the repository root:

```sh
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test .
docker run --rm connect-board-mobile-test
```

Verified on Qt 6.8.2 (Debian trixie) with offscreen software rendering; verification date 2026-12-17.

## Test targets

- `mobile-shell` (`tests/mobile/smoke.cpp`, preserved unchanged): sample grid, GIF viewer playback/pause, close-while-open behavior, back navigation, and non-GIF detail view.
- `mobile-board-flow` (`tests/mobile/board_flow.cpp`): fake API sign-in bootstrap, 25-post pagination across page boundaries with no duplicates, post detail merge, retract removal, refresh after retraction, and sign-out clearing posts/selection.

## Implemented client surface

- `ApiClient`: OIDC bearer token sign-in, account bootstrap, invitations/preview/accept/cancel, friends/blocks, received/sent feeds and cursors, authorized preview/media data fetching, post detail, hide/retract, multipart send with sender-scoped idempotency key reuse on retry, and sign-out cache/data clearing.
- `BoardModel`: paged received grid, preview/media loading, swipe/next/previous pagination across page boundaries, hide/retract actions, refresh, and signed-out clearing while preserving the desktop smoke fixture.
- QML screens: `Board.qml` grid/viewer with animated GIF pause/resume, still-image pinch zoom, previous/next, hide/retract, and accessible names; `Account.qml`, `Friends.qml`, and `Compose.qml` for connection management and note/attachment sending with visible pending/success/not-delivered states.

## Open gates

Physical/emulated Android build and two-device end-to-end verification, device-protected credential storage, and provider sign-out integration remain device/environment gates documented in the plan.
