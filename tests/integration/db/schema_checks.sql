\set ON_ERROR_STOP on
SET client_encoding = 'UTF8';

BEGIN;

CREATE OR REPLACE FUNCTION pg_temp.expect_error(p_sql text, p_sqlstate text, p_label text)
RETURNS void
LANGUAGE plpgsql
AS $fn$
BEGIN
    BEGIN
        EXECUTE p_sql;
    EXCEPTION WHEN OTHERS THEN
        IF SQLSTATE = p_sqlstate THEN
            RETURN;
        END IF;
        RAISE EXCEPTION 'test %: expected SQLSTATE %, got %: %', p_label, p_sqlstate, SQLSTATE, SQLERRM;
    END;
    RAISE EXCEPTION 'test %: expected SQLSTATE % but statement succeeded', p_label, p_sqlstate;
END;
$fn$;

INSERT INTO accounts (id, issuer, subject, email, display_name) VALUES
    ('11111111-1111-4111-8111-111111111111', 'https://id.example', 'alice', 'alice@example.com', 'Alice'),
    ('22222222-2222-4222-8222-222222222222', 'https://id.example', 'bob', 'bob@example.com', 'Bob'),
    ('33333333-3333-4333-8333-333333333333', 'https://id.example', 'carol', 'carol@example.com', 'Carol'),
    ('44444444-4444-4444-8444-444444444444', 'https://id.example', 'dave', 'dave@example.com', 'Dave');

SELECT pg_temp.expect_error($sql$
    INSERT INTO accounts (id, issuer, subject, email, display_name)
    VALUES ('55555555-5555-4555-8555-555555555555', 'https://id.example', 'alice', 'alice2@example.com', 'Alice Two')
$sql$, '23505', 'duplicate provider identity');

SELECT pg_temp.expect_error($sql$
    INSERT INTO accounts (issuer, subject, email, display_name)
    VALUES ('   ', 'blank-issuer', 'blank@example.com', 'Blank')
$sql$, '23514', 'blank issuer');

SELECT pg_temp.expect_error($sql$
    INSERT INTO accounts (issuer, subject, email, display_name)
    VALUES ('https://id.example', 'long-name', 'long@example.com', repeat('x', 101))
$sql$, '23514', 'display name over 100 characters');

SELECT pg_temp.expect_error($sql$
    INSERT INTO accounts (issuer, subject, email, display_name, created_at, deleted_at)
    VALUES ('https://id.example', 'bad-delete', 'bad@example.com', 'Bad', now(), now() - interval '1 second')
$sql$, '23514', 'deleted before created');

UPDATE accounts SET deleted_at = now() WHERE id = '44444444-4444-4444-8444-444444444444';

SELECT pg_temp.expect_error($sql$
    INSERT INTO accounts (issuer, subject, email, display_name)
    VALUES ('https://id.example', 'dave', 'dave2@example.com', 'Dave Two')
$sql$, '23505', 'deleted provider identity cannot be recreated');

DO $check$
BEGIN
    IF (SELECT count(*) FROM accounts WHERE issuer = 'https://id.example' AND subject = 'dave') <> 1 THEN
        RAISE EXCEPTION 'deleted account mapping was not retained';
    END IF;
END;
$check$;

INSERT INTO media (id, kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key) VALUES
    ('aaaaaaaa-0000-4000-8000-000000000001', 'jpeg', 'image/jpeg', 1024, 640, 480, 1, 'private/jpeg/1', 'private/preview/1'),
    ('aaaaaaaa-0000-4000-8000-000000000002', 'png', 'image/png', 10485760, 1200, 900, 1, 'private/png/2', 'private/preview/2'),
    ('aaaaaaaa-0000-4000-8000-000000000003', 'gif', 'image/gif', 842173, 480, 320, 2, 'private/gif/3', 'private/preview/3'),
    ('aaaaaaaa-0000-4000-8000-000000000004', 'png', 'image/png', 512, 64, 64, 1, 'private/png/4', 'private/preview/4');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 0, 10, 10, 1, 'private/bad/size0', 'private/preview/size0')
$sql$, '23514', 'media size zero');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 10485761, 10, 10, 1, 'private/bad/sizebig', 'private/preview/sizebig')
$sql$, '23514', 'media over 10 MiB');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/jpeg', 100, 10, 10, 1, 'private/bad/type', 'private/preview/type')
$sql$, '23514', 'media kind and content type mismatch');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('gif', 'image/gif', 100, 10, 10, 1, 'private/bad/gif1', 'private/preview/gif1')
$sql$, '23514', 'gif with one frame');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('jpeg', 'image/jpeg', 100, 10, 10, 2, 'private/bad/jpeg2', 'private/preview/jpeg2')
$sql$, '23514', 'jpeg with multiple frames');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 100, 0, 10, 1, 'private/bad/width', 'private/preview/width')
$sql$, '23514', 'media width zero');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 100, 10, 10, 1, 'private/jpeg/1', 'private/preview/dupkey')
$sql$, '23505', 'duplicate storage key');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 100, 10, 10, 1, 'private/png/dup-previews', 'private/preview/1')
$sql$, '23505', 'duplicate preview storage key');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key)
    VALUES ('png', 'image/png', 100, 10, 10, 1, 'private/same/key', 'private/same/key')
$sql$, '23514', 'storage key equals preview key');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key, uploaded_at, attached_at)
    VALUES ('png', 'image/png', 100, 10, 10, 1, 'private/bad/attached', 'private/preview/attached', now(), now() - interval '1 second')
$sql$, '23514', 'media attached before upload');

SELECT pg_temp.expect_error($sql$
    UPDATE media SET purge_requested_at = now() WHERE id = 'aaaaaaaa-0000-4000-8000-000000000004'
$sql$, '23514', 'purge requested without attachment or abandonment');

SELECT pg_temp.expect_error($sql$
    UPDATE media SET purged_at = now() WHERE id = 'aaaaaaaa-0000-4000-8000-000000000004'
$sql$, '23514', 'purged without purge request');

UPDATE media SET abandoned_at = uploaded_at, purge_requested_at = uploaded_at
WHERE id = 'aaaaaaaa-0000-4000-8000-000000000004';

INSERT INTO media_purge_jobs (id, media_id, reason, requested_at, due_at) VALUES
    ('bbbbbbbb-0000-4000-8000-000000000001', 'aaaaaaaa-0000-4000-8000-000000000004', 'abandoned_upload', now(), now() + interval '24 hours');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at)
    VALUES ('aaaaaaaa-0000-4000-8000-000000000004', 'abandoned_upload', now(), now() + interval '24 hours')
$sql$, '23505', 'duplicate pending purge job');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at)
    VALUES ('aaaaaaaa-0000-4000-8000-000000000003', 'retracted', now(), now() + interval '24 hours' + interval '1 second')
$sql$, '23514', 'purge deadline over 24 hours');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at)
    VALUES ('aaaaaaaa-0000-4000-8000-000000000003', 'retracted', now(), now() - interval '1 second')
$sql$, '23514', 'purge deadline before request');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media_purge_jobs (media_id, reason)
    VALUES ('aaaaaaaa-0000-4000-8000-000000000003', 'unknown_reason')
$sql$, '23514', 'invalid purge reason');

SELECT pg_temp.expect_error($sql$
    INSERT INTO media_purge_jobs (media_id, reason)
    VALUES ('aaaaaaaa-0000-4999-8000-000000000099', 'retracted')
$sql$, '23503', 'purge job invalid media reference');

INSERT INTO invitations (id, code, inviter_id) VALUES
    ('cccccccc-0000-4000-8000-000000000001', 'CB-7Q4M2XK9D3R8TW5N', '11111111-1111-4111-8111-111111111111');

DO $check$
BEGIN
    IF (SELECT expires_at - created_at FROM invitations WHERE id = 'cccccccc-0000-4000-8000-000000000001') <> interval '24 hours' THEN
        RAISE EXCEPTION 'invitation expiry is not exactly 24 hours';
    END IF;
    IF (SELECT code FROM invitations WHERE inviter_id = '11111111-1111-4111-8111-111111111111') <> 'CB-7Q4M2XK9D3R8TW5N' THEN
        RAISE EXCEPTION 'inviter cannot redisplay active invitation code';
    END IF;
END;
$check$;

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id)
    VALUES ('CB-7Q4M2XK9D3R8TW5N', '22222222-2222-4222-8222-222222222222')
$sql$, '23505', 'duplicate invitation code');

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id)
    VALUES ('bad code!', '11111111-1111-4111-8111-111111111111')
$sql$, '23514', 'invalid invitation code format');

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id, expires_at)
    VALUES ('BAD-EXPIRY', '11111111-1111-4111-8111-111111111111', now() + interval '23 hours')
$sql$, '23514', 'invitation expiry shorter than 24 hours');

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id, expires_at)
    VALUES ('LONG-EXPIRY', '11111111-1111-4111-8111-111111111111', now() + interval '25 hours')
$sql$, '23514', 'invitation expiry longer than 24 hours');

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id)
    VALUES ('BAD-INVITER', '99999999-9999-4999-8999-999999999999')
$sql$, '23503', 'invitation invalid inviter reference');

SELECT pg_temp.expect_error($sql$
    INSERT INTO invitations (code, inviter_id, acceptor_id, accepted_at)
    VALUES ('BAD-ACCEPTOR', '11111111-1111-4111-8111-111111111111', '99999999-9999-4999-8999-999999999999', now())
$sql$, '23503', 'invitation invalid acceptor reference');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222'
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'acceptor without acceptance time');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET accepted_at = now()
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'acceptance time without acceptor');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = inviter_id, accepted_at = now()
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'self-invite acceptance');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = expires_at
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'acceptance at expiry boundary');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = expires_at + interval '1 second'
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'acceptance after expiry');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = created_at - interval '1 second'
    WHERE id = 'cccccccc-0000-4000-8000-000000000001'
$sql$, '23514', 'acceptance before creation');

INSERT INTO invitations (id, code, inviter_id) VALUES
    ('cccccccc-0000-4000-8000-000000000002', 'ACCEPT-OK', '11111111-1111-4111-8111-111111111111');

UPDATE invitations
SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = created_at + interval '1 minute'
WHERE id = 'cccccccc-0000-4000-8000-000000000002';

SELECT pg_temp.expect_error($sql$
    UPDATE invitations SET canceled_at = now()
    WHERE id = 'cccccccc-0000-4000-8000-000000000002'
$sql$, '23514', 'accepted invitation cannot be canceled');

INSERT INTO invitations (id, code, inviter_id) VALUES
    ('cccccccc-0000-4000-8000-000000000003', 'CANCEL-ME', '11111111-1111-4111-8111-111111111111');

UPDATE invitations SET canceled_at = now()
WHERE id = 'cccccccc-0000-4000-8000-000000000003';

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = now()
    WHERE id = 'cccccccc-0000-4000-8000-000000000003'
$sql$, '23514', 'canceled invitation cannot be accepted');

INSERT INTO invitations (id, code, inviter_id, created_at, expires_at) VALUES
    ('cccccccc-0000-4000-8000-000000000004', 'EXPIRED-CODE', '11111111-1111-4111-8111-111111111111', now() - interval '25 hours', now() - interval '1 hour');

SELECT pg_temp.expect_error($sql$
    UPDATE invitations
    SET acceptor_id = '22222222-2222-4222-8222-222222222222', accepted_at = now()
    WHERE id = 'cccccccc-0000-4000-8000-000000000004'
$sql$, '23514', 'expired invitation cannot be accepted');

INSERT INTO friendships (id, account_low, account_high) VALUES
    ('eeeeeeee-0000-4000-8000-000000000001', '11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222');

SELECT pg_temp.expect_error($sql$
    INSERT INTO friendships (account_low, account_high)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222')
$sql$, '23505', 'duplicate canonical friendship');

SELECT pg_temp.expect_error($sql$
    INSERT INTO friendships (account_low, account_high)
    VALUES ('22222222-2222-4222-8222-222222222222', '11111111-1111-4111-8111-111111111111')
$sql$, '23514', 'non-canonical friendship order');

SELECT pg_temp.expect_error($sql$
    INSERT INTO friendships (account_low, account_high)
    VALUES ('11111111-1111-4111-8111-111111111111', '11111111-1111-4111-8111-111111111111')
$sql$, '23514', 'self friendship');

SELECT pg_temp.expect_error($sql$
    INSERT INTO friendships (account_low, account_high)
    VALUES ('00000000-0000-4000-8000-000000000001', '11111111-1111-4111-8111-111111111111')
$sql$, '23503', 'friendship invalid account reference');

INSERT INTO blocks (blocker_id, blocked_id) VALUES
    ('11111111-1111-4111-8111-111111111111', '33333333-3333-4333-8333-333333333333');

INSERT INTO blocks (blocker_id, blocked_id) VALUES
    ('33333333-3333-4333-8333-333333333333', '11111111-1111-4111-8111-111111111111');

SELECT pg_temp.expect_error($sql$
    INSERT INTO blocks (blocker_id, blocked_id)
    VALUES ('11111111-1111-4111-8111-111111111111', '33333333-3333-4333-8333-333333333333')
$sql$, '23505', 'duplicate directional block');

SELECT pg_temp.expect_error($sql$
    INSERT INTO blocks (blocker_id, blocked_id)
    VALUES ('11111111-1111-4111-8111-111111111111', '11111111-1111-4111-8111-111111111111')
$sql$, '23514', 'self block');

SELECT pg_temp.expect_error($sql$
    INSERT INTO blocks (blocker_id, blocked_id)
    VALUES ('11111111-1111-4111-8111-111111111111', '99999999-9999-4999-8999-999999999999')
$sql$, '23503', 'block invalid account reference');

INSERT INTO posts (id, sender_id, recipient_id, note, media_id, created_at, idempotency_key, payload_fingerprint) VALUES
    ('dddddddd-dddd-4ddd-8ddd-dddddddddddd', '11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Remember to bring the blue notebook.', 'aaaaaaaa-0000-4000-8000-000000000003', '2026-12-17T03:30:00Z', '6f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('ab', 32), 'hex'));

UPDATE media SET attached_at = GREATEST(media.uploaded_at, posts.created_at)
FROM posts
WHERE posts.media_id = media.id AND posts.id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd';

INSERT INTO posts (id, sender_id, recipient_id, note, media_id, created_at, idempotency_key, payload_fingerprint) VALUES
    ('ffffffff-ffff-4fff-8fff-ffffffffffff', '33333333-3333-4333-8333-333333333333', '22222222-2222-4222-8222-222222222222', NULL, 'aaaaaaaa-0000-4000-8000-000000000002', '2026-12-17T03:30:00Z', '6f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('cd', 32), 'hex'));

UPDATE media SET attached_at = GREATEST(media.uploaded_at, posts.created_at)
FROM posts
WHERE posts.media_id = media.id AND posts.id = 'ffffffff-ffff-4fff-8fff-ffffffffffff';

INSERT INTO posts (id, sender_id, recipient_id, note, media_id, created_at, idempotency_key, payload_fingerprint) VALUES
    ('12345678-1234-4123-8123-123456789abc', '22222222-2222-4222-8222-222222222222', '11111111-1111-4111-8111-111111111111', repeat(chr(128512), 2000), 'aaaaaaaa-0000-4000-8000-000000000001', '2026-12-17T03:31:00Z', '7a1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('ef', 32), 'hex'));

UPDATE media SET attached_at = GREATEST(media.uploaded_at, posts.created_at)
FROM posts
WHERE posts.media_id = media.id AND posts.id = '12345678-1234-4123-8123-123456789abc';

DO $check$
DECLARE
    ordered uuid[];
BEGIN
    SELECT array_agg(id ORDER BY created_at DESC, id DESC)
    INTO ordered
    FROM posts
    WHERE recipient_id = '22222222-2222-4222-8222-222222222222';

    IF ordered <> ARRAY[
        'ffffffff-ffff-4fff-8fff-ffffffffffff'::uuid,
        'dddddddd-dddd-4ddd-8ddd-dddddddddddd'::uuid
    ] THEN
        RAISE EXCEPTION 'equal timestamp feed ordering is not deterministic: %', ordered;
    END IF;

    IF (SELECT char_length(note) FROM posts WHERE id = '12345678-1234-4123-8123-123456789abc') <> 2000 THEN
        RAISE EXCEPTION 'Unicode note code point count is wrong';
    END IF;
END;
$check$;

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Same key reuse', '6f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23505', 'same sender idempotency key reuse');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '11111111-1111-4111-8111-111111111111', 'Self post', '8a1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'self post');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', '9a1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'post with neither note nor media');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', '', 'aa1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'empty note');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', '    ', 'ab1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'whitespace-only note');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', repeat('a', 2001), 'ac1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'note over 2000 characters');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', repeat(chr(128512), 2001), 'ad1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'Unicode note over 2000 code points');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('99999999-9999-4999-8999-999999999999', '22222222-2222-4222-8222-222222222222', 'Bad sender', 'ae1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23503', 'post invalid sender reference');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '99999999-9999-4999-8999-999999999999', 'Bad recipient', 'af1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23503', 'post invalid recipient reference');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, media_id, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Bad media', '99999999-9999-4999-8999-999999999999', 'b01c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23503', 'post invalid media reference');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Short fingerprint', 'b11c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 31), 'hex'))
$sql$, '23514', 'payload fingerprint wrong length');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, created_at, recipient_hidden_at, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Hidden too early', now(), now() - interval '1 second', 'b21c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'hidden before creation');

SELECT pg_temp.expect_error($sql$
    INSERT INTO posts (sender_id, recipient_id, note, created_at, retracted_at, idempotency_key, payload_fingerprint)
    VALUES ('11111111-1111-4111-8111-111111111111', '22222222-2222-4222-8222-222222222222', 'Retracted too early', now(), now() - interval '1 second', 'b31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d', decode(repeat('11', 32), 'hex'))
$sql$, '23514', 'retracted before creation');

UPDATE posts
SET recipient_hidden_at = created_at + interval '1 minute'
WHERE id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd';

DO $check$
BEGIN
    IF (SELECT count(*) FROM posts WHERE id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd' AND recipient_hidden_at IS NOT NULL AND retracted_at IS NULL) <> 1 THEN
        RAISE EXCEPTION 'recipient hide did not persist independently';
    END IF;
    IF (SELECT count(*) FROM posts WHERE id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd') <> 1 THEN
        RAISE EXCEPTION 'hide deleted the post';
    END IF;
END;
$check$;

UPDATE posts
SET retracted_at = created_at + interval '2 minutes'
WHERE id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd';

DO $check$
BEGIN
    IF (SELECT count(*) FROM posts WHERE id = 'dddddddd-dddd-4ddd-8ddd-dddddddddddd' AND recipient_hidden_at IS NOT NULL AND retracted_at IS NOT NULL) <> 1 THEN
        RAISE EXCEPTION 'retraction timestamp did not persist';
    END IF;
END;
$check$;

INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at)
VALUES ('aaaaaaaa-0000-4000-8000-000000000002', 'retracted', now(), now() + interval '24 hours');

UPDATE media SET purge_requested_at = now()
WHERE id = 'aaaaaaaa-0000-4000-8000-000000000002';

SELECT pg_temp.expect_error($sql$
    DELETE FROM media WHERE id = 'aaaaaaaa-0000-4000-8000-000000000003'
$sql$, '23503', 'published media cannot be deleted while referenced');

DELETE FROM posts WHERE id = 'ffffffff-ffff-4fff-8fff-ffffffffffff';

DO $check$
BEGIN
    IF (SELECT count(*) FROM media WHERE id = 'aaaaaaaa-0000-4000-8000-000000000002') <> 1 THEN
        RAISE EXCEPTION 'media did not survive post deletion';
    END IF;
    IF (SELECT count(*) FROM media_purge_jobs WHERE media_id = 'aaaaaaaa-0000-4000-8000-000000000002') <> 1 THEN
        RAISE EXCEPTION 'pending purge did not survive post deletion';
    END IF;
END;
$check$;

UPDATE media_purge_jobs
SET completed_at = now()
WHERE media_id = 'aaaaaaaa-0000-4000-8000-000000000002';

INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at)
VALUES ('aaaaaaaa-0000-4000-8000-000000000002', 'account_deleted', now(), now() + interval '12 hours');

DO $check$
DECLARE
    def text;
BEGIN
    SELECT pg_get_indexdef('posts_received_feed_idx'::regclass) INTO def;
    IF def NOT LIKE '%(recipient_id, created_at DESC, id DESC)%' THEN
        RAISE EXCEPTION 'received feed index definition mismatch: %', def;
    END IF;

    SELECT pg_get_indexdef('posts_sent_feed_idx'::regclass) INTO def;
    IF def NOT LIKE '%(sender_id, created_at DESC, id DESC)%' THEN
        RAISE EXCEPTION 'sent feed index definition mismatch: %', def;
    END IF;

    SELECT pg_get_indexdef('posts_created_at_idx'::regclass) INTO def;
    IF def NOT LIKE '%(created_at)%' THEN
        RAISE EXCEPTION 'expiry index definition mismatch: %', def;
    END IF;
END;
$check$;

ROLLBACK;
