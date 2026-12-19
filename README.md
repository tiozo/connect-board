# Connect Board

A private app for a small group of friends. You send one friend a note, a picture or a GIF, and it
disappears for both of you after 24 hours.

- **No passwords or email.** Your device holds the login key. You join with a friend's invite link.
- **Little is stored.** The server keeps nicknames, friendships, invitations and public keys. Posts
  are deleted after 24 hours and never backed up. Invitations are deleted once used.

**Just want to use the app?** Read the [user guide](docs/user-guide.md).

| Folder | What it holds |
|---|---|
| `mobile/` | The app (Qt 6, C++ and QML), including the Android build |
| `server/` | The API server and database schema (C++, PostgreSQL) |
| `contracts/` | The API description |
| `deploy/` | Server image, backup and restore, and the [home server](deploy/home/README.md) |
| `dev/` | Running everything on one computer: see [dev/README.md](dev/README.md) |
| `docs/` | [Requirements](docs/requirements.md) and screenshots |
| `tests/` | Automated tests |

## How a build works

1. Docker downloads Qt, Android tools and OpenSSL at fixed versions. Each download is checked against
   a checksum or signature, apart from the gaps listed below.
2. The code is compiled in a throwaway container. No passwords or signing keys are in it.
3. **Server:** only the finished programs and the libraries they need go into a fresh Debian image,
   with the latest Debian security updates. It runs as a user without admin rights.
4. **Android app:** a second container signs it. That container has no network access.

```sh
docker build --pull -f deploy/Dockerfile -t connect-board-server:dev .   # server
bash dev/run.sh release                                                  # Android app
```

### Automatic builds

GitLab builds the Android app for every commit (`.gitlab-ci.yml`). On a protected branch it also signs
the app, ready to install: **Build > Artifacts**, or the `sign` job. Files are kept for 30 days. Each
build gets a higher version number, so it installs over the one before.

GitLab needs this once:

1. **Settings > Repository > Protected branches:** `main`, which only maintainers may push to.
2. **Settings > CI/CD > Variables**, both *protected*, *masked* and hidden:
   - `ANDROID_KEYSTORE_BASE64`: `dev/.android/release.keystore` as one line of base64
   - `ANDROID_KEYSTORE_PASSWORD`: the contents of `dev/.android/release.password`
3. Keep the project private. Anyone who can change a protected branch can get the signing key.

The first build on `main` also prepares the build tools, which takes much longer. Later builds reuse
them until their versions change.

## Tests

```sh
bash tests/integration/server/run.sh    # server
bash tests/integration/db/run.sh        # database rules
bash tests/integration/backup/run.sh    # backup and restore
bash tests/integration/home/run.sh      # rehearses the home server, after the other builds
bash tests/e2e/run.sh                   # two app clients against a real server
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test . && docker run --rm connect-board-mobile-test
```

## Security tracking

Last check: **19 December 2026**. The server image was scanned with Trivy: nothing serious has a fix
that is missing. Qt and OpenSSL in
the Android app were compared with their official advisories. This is not a review of the app's own
code, and the app's Java libraries were not scanned.

### Fixed

| Problem | Fix |
|---|---|
| CVE-2026-110944: a stranger could use up the server's memory | Qt 6.8.2 to 6.12.1 |
| About 30 more Qt advisories, most in parts the app does not use | Qt 6.8.2 to 6.12.1 |
| The Android app carried OpenSSL 3.1.8, which gets no more fixes | OpenSSL 3.5.10, built from the official source |
| Outdated database image, and a false error on every restore | PostgreSQL 16 to 17 |
| Oversized requests were held in memory before being refused | The server refuses anything over 11 MB as soon as it is announced |
| Debian fixes newer than the base image were missed | Updates are installed during the build |
| The Qt download tool's own packages were not checked | Fixed versions with checksums in `tools/aqt-requirements.txt` |
| The app was signed in a container with network access | Signing runs without a network |
| A failed backup could look complete | Only a finished backup gets its final name |
| The server used the database as its administrator | A login that can only read and change rows |
| The app allowed plain http | The release allows only https. Test builds are a separate app |
| The app's signing password was in the code | A new random password, kept outside the repository |
| A changed backup could pass as real | `age` encryption, which refuses any change. Only the server has the key |
| Invitations were kept forever, so the server remembered who invited whom | Finished invitations are deleted within 15 minutes and left out of backups |

### Open

| Problem | Risk | Plan |
|---|---|---|
| Debian has no fix yet for 176 advisories in the server image. One is critical (CVE-2026-6653, libxml2), in a library the server code does not call. | Low | Rebuild and scan every month |
| The device key is a plain file in the app's private storage | Medium | Move it to the Android Keystore |
| Backups are on the same disk as the data | Medium | Copy them to another computer |
| The database image has serious advisories in `gosu` and BusyBox. The home setup never runs `gosu`, and the database cannot be reached from outside. | Low | Pull the image every month |
| Gradle's downloaded libraries are not checked against checksums | Low | Turn on Gradle dependency verification |
| Base images follow a version name, not an exact fingerprint | Low | Decide together with the monthly rebuild |

### Every month

1. Rebuild with `--pull`, run the tests, and scan the server image again.
2. Check [Qt](https://www.qt.io/security-advisories) and
   [OpenSSL](https://openssl-library.org/news/vulnerabilities/) for new advisories.
3. Update the date and tables above.

## Next steps

1. Home server setup
   - Install the server on the machine, then turn on https and measure the speed with real photos
   - An outside check of `/health` that alerts your phone
   - Copy backups to another computer
2. Test the Qt 6.12.1 build on a phone
3. Android Keystore for the device key, and invite links that open the app
4. Download of the app on the welcome page
5. Invite the first friend
6. Try an iPhone build
