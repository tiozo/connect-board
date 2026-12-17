# Run Connect Board locally

Needs Docker. On Windows, run these from Git Bash. App windows open through WSLg, which comes
with Docker Desktop's WSL 2 backend.

```sh
bash dev/run.sh server       # database and API on http://127.0.0.1:8080
bash dev/run.sh app alice    # opens the app signed in as Alice
bash dev/run.sh app bob      # in a second terminal
```

The first app build downloads Qt and can take 10 minutes or more.

To connect the two accounts, create a code under **Friends** in one window and enter it in the
other.

- Any lowercase name works as an account and is created at first sign-in.
- To send pictures, put them in `dev/attachments/`. The file picker shows that folder as
  `/root/attachments`.
- Posts disappear after 24 hours. A cleanup service deletes them, as in production.
- The database is set up only once. After a change to `server/db/001_initial.sql`, run `reset`.
- A deleted account can't sign in again. Use another name, or reset.
- `bash dev/token.sh alice` prints a token, valid for 12 hours, for use with `curl`.

```sh
bash dev/run.sh stop         # keeps the data
bash dev/run.sh reset        # deletes all local accounts and posts
```

The signing key in `dev/.keys/` is created on your machine and ignored by Git. Only this local
server trusts it. Don't use these files for staging or production.

## Tests

```sh
docker build -f tests/mobile/Dockerfile -t connect-board-mobile-test .
docker run --rm connect-board-mobile-test
bash tests/integration/server/run.sh
bash tests/e2e/run.sh        # two app clients against the real server
```
