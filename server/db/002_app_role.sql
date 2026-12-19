-- What the running server may do: read and change rows, but not change tables, read server files or
-- create logins. The setup gives this role a password (deploy/home/database/app-login.sh).
DO $$
BEGIN
    CREATE ROLE connectboard_app NOLOGIN;
EXCEPTION WHEN duplicate_object OR unique_violation THEN
    NULL;
END
$$;

GRANT SELECT, INSERT, UPDATE, DELETE ON
    accounts, credentials, login_challenges, sessions, media, media_purge_jobs,
    invitations, friendships, blocks, posts
    TO connectboard_app;
