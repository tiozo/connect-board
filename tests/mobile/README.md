# Mobile desktop checks (Steps 8-9)

Build and run from the repository root:

```sh
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test .
docker run --rm connect-board-mobile-test
```

Verified on Qt 6.8.2 (Debian trixie) with offscreen software rendering; verification date 2026-12-17.

## Test targets

- `mobile-shell` (`smoke.cpp`): drives the real screens with mouse input. GIF playback, sign-in, navigation and back, scroll position, swipe and zoom, retract confirmation, invite preview, composing with a picture, retry, and an expired session.
- `mobile-board-flow` (`board_flow.cpp`): app logic without screens. Both feeds, paging, refresh, hide, retract, block, retry keys, attachment limits, expired sessions and account deletion.
- `fake_api_server.h`: the in-memory server both use. It enforces sender and recipient roles.
- `tests/e2e/run.sh`: the same client code for two accounts against the real server.

See `docs/requirements.md` for which requirement each covers.

## Open gates

Physical/emulated Android build and two-device end-to-end verification, device-protected credential storage, and provider sign-out integration remain device/environment gates documented in the plan.
