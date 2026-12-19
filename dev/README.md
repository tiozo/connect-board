# Run Connect Board locally

Needs Docker. On Windows, run these from Git Bash. App windows open through WSLg, which comes
with Docker Desktop's WSL 2 backend.

```sh
bash dev/run.sh server       # database and API on http://127.0.0.1:8080
bash dev/run.sh invite       # prints an invite link for the first person
bash dev/run.sh app alice    # opens the app on Alice's device
bash dev/run.sh app bob      # in a second terminal
```

The first app build downloads Qt and can take 10 minutes or more.

Join as Alice with the printed link. Then make a new invite under **Friends** and paste its link as
Bob, which also makes them friends.

- Any lowercase name works as a device. Each keeps its own login key in a Docker volume, so the
  next run signs in by itself.
- To send pictures, put them in `dev/attachments/`. The file picker shows that folder as
  `/root/attachments`.
- Posts disappear after 24 hours. A cleanup service deletes them, as in production.
- Database changes go in a new file in `server/db/`. The next `server` run applies it. Data from
  before 19 December 2026 needs one `reset`.

```sh
bash dev/run.sh stop         # keeps the data
bash dev/run.sh reset        # deletes all local accounts, posts and device keys
```

Don't use these files for staging or production.

## Run it on an Android phone

Needs Android 9 or newer on a 64-bit phone, connected with Google's `adb`. Set `ADB` to its path if
it isn't on the `PATH`, and `ANDROID_SERIAL` if `adb devices` lists more than one entry.

```sh
bash dev/run.sh apk          # builds dev/.android/connect-board-test.apk
adb install -r dev/.android/connect-board-test.apk
bash dev/run.sh phone        # starts the server for the phone and prints an invite link
```

- Building accepts the [Android SDK license](https://developer.android.com/studio/terms).
- The test build is its own app, called "Board test". It sits next to the real app and has its own login.
- The phone reaches the server through `adb`, so run `phone` again after reconnecting.
- It allows plain http and is for testing only.

## Build the app for friends

```sh
bash dev/run.sh release      # builds dev/.android/connect-board.apk, which allows only https
```

- Raise `QT_ANDROID_VERSION_CODE` in `mobile/CMakeLists.txt` for every new version.
- Keep copies of `dev/.android/release.keystore` and `release.password` in a safe place, never in Git.
  Without both, friends can't update: they must reinstall, which loses their accounts.

## Tests

```sh
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test .
docker run --rm connect-board-mobile-test
bash tests/integration/server/run.sh
bash tests/e2e/run.sh        # two app clients against the real server
```
