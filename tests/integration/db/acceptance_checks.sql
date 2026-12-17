\set ON_ERROR_STOP on

BEGIN;

CREATE OR REPLACE FUNCTION pg_temp.expect_accept_error(
    p_code text,
    p_acceptor uuid,
    p_expected text,
    p_label text
)
RETURNS void
LANGUAGE plpgsql
AS $fn$
BEGIN
    BEGIN
        PERFORM accept_invitation(p_code, p_acceptor);
    EXCEPTION WHEN OTHERS THEN
        IF SQLERRM = p_expected THEN
            RETURN;
        END IF;
        RAISE EXCEPTION 'test %: expected error %, got %', p_label, p_expected, SQLERRM;
    END;
    RAISE EXCEPTION 'test %: expected error %, but acceptance succeeded', p_label, p_expected;
END;
$fn$;

INSERT INTO accounts (id, issuer, subject, email, display_name) VALUES
    ('10000000-0000-4000-8000-000000000001', 'https://id.example', 'seq-alice', 'seqa@example.com', 'Seq Alice'),
    ('20000000-0000-4000-8000-000000000001', 'https://id.example', 'seq-bob', 'seqb@example.com', 'Seq Bob'),
    ('30000000-0000-4000-8000-000000000001', 'https://id.example', 'seq-carol', 'seqc@example.com', 'Seq Carol');

INSERT INTO invitations (code, inviter_id, canceled_at)
VALUES ('CANCEL-TEST', '10000000-0000-4000-8000-000000000001', now());

SELECT pg_temp.expect_accept_error('CANCEL-TEST', '20000000-0000-4000-8000-000000000001', 'invitation_unavailable', 'canceled invitation');

INSERT INTO invitations (code, inviter_id, created_at, expires_at)
VALUES ('EXPIRED-TEST', '10000000-0000-4000-8000-000000000001', now() - interval '25 hours', now() - interval '1 hour');

SELECT pg_temp.expect_accept_error('EXPIRED-TEST', '20000000-0000-4000-8000-000000000001', 'invitation_unavailable', 'expired invitation');
SELECT pg_temp.expect_accept_error('EXPIRED-TEST', '10000000-0000-4000-8000-000000000001', 'invitation_unavailable', 'expired self invitation');

INSERT INTO invitations (code, inviter_id)
VALUES ('BLOCKED-TEST', '10000000-0000-4000-8000-000000000001');

INSERT INTO blocks (blocker_id, blocked_id)
VALUES ('10000000-0000-4000-8000-000000000001', '20000000-0000-4000-8000-000000000001');

SELECT pg_temp.expect_accept_error('BLOCKED-TEST', '20000000-0000-4000-8000-000000000001', 'blocked', 'blocked invitation');

INSERT INTO invitations (code, inviter_id)
VALUES ('BLOCKED-REVERSE', '10000000-0000-4000-8000-000000000001');

DELETE FROM blocks;

INSERT INTO blocks (blocker_id, blocked_id)
VALUES ('20000000-0000-4000-8000-000000000001', '10000000-0000-4000-8000-000000000001');

SELECT pg_temp.expect_accept_error('BLOCKED-REVERSE', '20000000-0000-4000-8000-000000000001', 'blocked', 'reverse blocked invitation');

DELETE FROM blocks;

INSERT INTO invitations (code, inviter_id)
VALUES ('SELF-TEST', '10000000-0000-4000-8000-000000000001');

SELECT pg_temp.expect_accept_error('SELF-TEST', '10000000-0000-4000-8000-000000000001', 'self_invite', 'self invitation');

SELECT pg_temp.expect_accept_error('NO-SUCH-CODE', '20000000-0000-4000-8000-000000000001', 'invitation_unavailable', 'missing invitation');

DO $check$
BEGIN
    IF (SELECT count(*) FROM invitations WHERE code IN ('CANCEL-TEST', 'EXPIRED-TEST', 'BLOCKED-TEST', 'BLOCKED-REVERSE', 'SELF-TEST') AND acceptor_id IS NULL AND accepted_at IS NULL) <> 5 THEN
        RAISE EXCEPTION 'rejected acceptance attempts mutated invitation state';
    END IF;
    IF (SELECT count(*) FROM friendships) <> 0 THEN
        RAISE EXCEPTION 'rejected acceptance attempts created friendships';
    END IF;
END;
$check$;

INSERT INTO invitations (code, inviter_id)
VALUES ('GOOD-TEST', '10000000-0000-4000-8000-000000000001');

SELECT accept_invitation('GOOD-TEST', '20000000-0000-4000-8000-000000000001') AS accepted_friendship_id;

DO $check$
BEGIN
    IF (SELECT count(*) FROM invitations WHERE code = 'GOOD-TEST' AND acceptor_id = '20000000-0000-4000-8000-000000000001' AND accepted_at IS NOT NULL) <> 1 THEN
        RAISE EXCEPTION 'successful acceptance did not consume invitation';
    END IF;
    IF (SELECT count(*) FROM friendships WHERE account_low = '10000000-0000-4000-8000-000000000001' AND account_high = '20000000-0000-4000-8000-000000000001') <> 1 THEN
        RAISE EXCEPTION 'successful acceptance did not create canonical friendship';
    END IF;
END;
$check$;

INSERT INTO invitations (code, inviter_id)
VALUES ('DUP-FRIEND', '10000000-0000-4000-8000-000000000001');

SELECT pg_temp.expect_accept_error('DUP-FRIEND', '20000000-0000-4000-8000-000000000001', 'already_friends', 'existing friendship');

DO $check$
BEGIN
    IF (SELECT count(*) FROM invitations WHERE code = 'DUP-FRIEND' AND acceptor_id IS NULL AND accepted_at IS NULL) <> 1 THEN
        RAISE EXCEPTION 'already-friends attempt mutated invitation state';
    END IF;
    IF (SELECT count(*) FROM friendships) <> 1 THEN
        RAISE EXCEPTION 'already-friends attempt changed friendship count';
    END IF;
END;
$check$;

ROLLBACK;
