-- connectboard-migrate runs each file here once, in order and in its own transaction.

CREATE TABLE accounts (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    -- A nickname the person picked. It is overwritten when the account is deleted.
    display_name text NOT NULL,
    created_at timestamptz NOT NULL DEFAULT now(),
    -- Last sign-in. Cleanup deletes accounts that stay unused.
    last_used_at timestamptz NOT NULL DEFAULT now(),
    deleted_at timestamptz,
    CONSTRAINT accounts_display_name_length CHECK (char_length(display_name) BETWEEN 1 AND 100),
    CONSTRAINT accounts_deleted_after_created CHECK (deleted_at IS NULL OR deleted_at >= created_at)
);

CREATE INDEX accounts_last_used_idx ON accounts (last_used_at) WHERE deleted_at IS NULL;

-- How an account proves who it is. The primary key allows one device per person.
CREATE TABLE credentials (
    account_id uuid PRIMARY KEY REFERENCES accounts (id) ON DELETE CASCADE,
    method text NOT NULL,
    public_key bytea NOT NULL,
    created_at timestamptz NOT NULL DEFAULT now(),
    CONSTRAINT credentials_method_check CHECK (method IN ('device_key')),
    CONSTRAINT credentials_public_key_length_check CHECK (octet_length(public_key) BETWEEN 1 AND 1024),
    CONSTRAINT credentials_public_key_unique UNIQUE (public_key)
);

-- Random values a device signs to prove it holds its key. Each is deleted when used.
CREATE TABLE login_challenges (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    nonce bytea NOT NULL,
    expires_at timestamptz NOT NULL DEFAULT (now() + interval '2 minutes'),
    CONSTRAINT login_challenges_nonce_length_check CHECK (octet_length(nonce) = 32)
);

CREATE INDEX login_challenges_expires_at_idx ON login_challenges (expires_at);

-- Only a hash is stored, so reading this table does not let anyone sign in.
CREATE TABLE sessions (
    token_hash bytea PRIMARY KEY,
    account_id uuid NOT NULL REFERENCES accounts (id) ON DELETE CASCADE,
    expires_at timestamptz NOT NULL DEFAULT (now() + interval '12 hours'),
    CONSTRAINT sessions_token_hash_length_check CHECK (octet_length(token_hash) = 32)
);

CREATE INDEX sessions_account_id_idx ON sessions (account_id);
CREATE INDEX sessions_expires_at_idx ON sessions (expires_at);

CREATE TABLE media (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    kind text NOT NULL,
    content_type text NOT NULL,
    size_bytes integer NOT NULL,
    width integer NOT NULL,
    height integer NOT NULL,
    frame_count integer NOT NULL,
    storage_key text NOT NULL,
    preview_storage_key text NOT NULL,
    uploaded_at timestamptz NOT NULL DEFAULT now(),
    attached_at timestamptz,
    abandoned_at timestamptz,
    purge_requested_at timestamptz,
    purged_at timestamptz,
    CONSTRAINT media_kind_check CHECK (kind IN ('jpeg', 'png', 'gif')),
    CONSTRAINT media_content_type_check CHECK (
        (kind = 'jpeg' AND content_type = 'image/jpeg') OR
        (kind = 'png' AND content_type = 'image/png') OR
        (kind = 'gif' AND content_type = 'image/gif')
    ),
    CONSTRAINT media_size_check CHECK (size_bytes BETWEEN 1 AND 10485760),
    CONSTRAINT media_dimensions_check CHECK (width >= 1 AND height >= 1),
    CONSTRAINT media_frame_count_check CHECK (
        (kind = 'gif' AND frame_count >= 2) OR
        (kind IN ('jpeg', 'png') AND frame_count = 1)
    ),
    CONSTRAINT media_storage_key_not_blank CHECK (char_length(btrim(storage_key)) > 0),
    CONSTRAINT media_preview_storage_key_not_blank CHECK (char_length(btrim(preview_storage_key)) > 0),
    CONSTRAINT media_storage_keys_distinct CHECK (storage_key <> preview_storage_key),
    CONSTRAINT media_storage_key_unique UNIQUE (storage_key),
    CONSTRAINT media_preview_storage_key_unique UNIQUE (preview_storage_key),
    CONSTRAINT media_attached_after_upload CHECK (attached_at IS NULL OR attached_at >= uploaded_at),
    CONSTRAINT media_abandoned_after_upload CHECK (abandoned_at IS NULL OR abandoned_at >= uploaded_at),
    CONSTRAINT media_not_attached_and_abandoned CHECK (attached_at IS NULL OR abandoned_at IS NULL),
    CONSTRAINT media_purge_requested_after_upload CHECK (purge_requested_at IS NULL OR purge_requested_at >= uploaded_at),
    CONSTRAINT media_purged_after_purge_requested CHECK (
        purged_at IS NULL OR (purge_requested_at IS NOT NULL AND purged_at >= purge_requested_at)
    ),
    CONSTRAINT media_purge_requires_source CHECK (
        purge_requested_at IS NULL OR attached_at IS NOT NULL OR abandoned_at IS NOT NULL
    )
);

CREATE INDEX media_pending_purge_idx
    ON media (purge_requested_at)
    WHERE purge_requested_at IS NOT NULL AND purged_at IS NULL;

CREATE INDEX media_abandoned_upload_idx
    ON media (abandoned_at)
    WHERE abandoned_at IS NOT NULL AND purged_at IS NULL;

CREATE TABLE media_purge_jobs (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    media_id uuid NOT NULL REFERENCES media (id) ON DELETE RESTRICT,
    reason text NOT NULL,
    requested_at timestamptz NOT NULL DEFAULT now(),
    due_at timestamptz NOT NULL DEFAULT (now() + interval '24 hours'),
    completed_at timestamptz,
    CONSTRAINT media_purge_jobs_reason_check CHECK (reason IN ('retracted', 'account_deleted', 'abandoned_upload', 'expired')),
    CONSTRAINT media_purge_jobs_due_check CHECK (
        due_at >= requested_at AND due_at <= requested_at + interval '24 hours'
    ),
    CONSTRAINT media_purge_jobs_completed_check CHECK (completed_at IS NULL OR completed_at >= requested_at)
);

CREATE UNIQUE INDEX media_purge_jobs_one_pending_per_media_idx
    ON media_purge_jobs (media_id)
    WHERE completed_at IS NULL;

CREATE INDEX media_purge_jobs_pending_due_idx
    ON media_purge_jobs (due_at)
    WHERE completed_at IS NULL;

CREATE TABLE invitations (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    code text NOT NULL,
    -- Empty for a code made on the server, which lets someone join without adding a friend.
    inviter_id uuid REFERENCES accounts (id) ON DELETE RESTRICT,
    acceptor_id uuid REFERENCES accounts (id) ON DELETE RESTRICT,
    created_at timestamptz NOT NULL DEFAULT now(),
    expires_at timestamptz NOT NULL DEFAULT (now() + interval '24 hours'),
    accepted_at timestamptz,
    canceled_at timestamptz,
    CONSTRAINT invitations_code_unique UNIQUE (code),
    CONSTRAINT invitations_code_format_check CHECK (char_length(code) BETWEEN 1 AND 256 AND code ~ '^[A-Za-z0-9_-]+$'),
    CONSTRAINT invitations_exact_expiry_check CHECK (expires_at = created_at + interval '24 hours'),
    CONSTRAINT invitations_acceptor_pair_check CHECK ((acceptor_id IS NULL) = (accepted_at IS NULL)),
    CONSTRAINT invitations_not_self_accept_check CHECK (acceptor_id IS NULL OR acceptor_id <> inviter_id),
    CONSTRAINT invitations_accepted_not_canceled_check CHECK (accepted_at IS NULL OR canceled_at IS NULL),
    CONSTRAINT invitations_accepted_before_expiry_check CHECK (
        accepted_at IS NULL OR (accepted_at >= created_at AND accepted_at < expires_at)
    ),
    CONSTRAINT invitations_canceled_after_created_check CHECK (canceled_at IS NULL OR canceled_at >= created_at)
);

CREATE INDEX invitations_inviter_list_idx ON invitations (inviter_id, created_at DESC, id DESC);

CREATE TABLE friendships (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    account_low uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    account_high uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    friends_since timestamptz NOT NULL DEFAULT now(),
    CONSTRAINT friendships_canonical_pair_check CHECK (account_low < account_high),
    CONSTRAINT friendships_unique_pair UNIQUE (account_low, account_high)
);

CREATE INDEX friendships_account_high_idx ON friendships (account_high);

CREATE TABLE blocks (
    blocker_id uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    blocked_id uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    created_at timestamptz NOT NULL DEFAULT now(),
    CONSTRAINT blocks_primary_key PRIMARY KEY (blocker_id, blocked_id),
    CONSTRAINT blocks_not_self_check CHECK (blocker_id <> blocked_id)
);

CREATE INDEX blocks_blocked_id_idx ON blocks (blocked_id);

CREATE TABLE posts (
    id uuid PRIMARY KEY DEFAULT gen_random_uuid(),
    sender_id uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    recipient_id uuid NOT NULL REFERENCES accounts (id) ON DELETE RESTRICT,
    note text,
    media_id uuid REFERENCES media (id) ON DELETE RESTRICT,
    created_at timestamptz NOT NULL DEFAULT now(),
    recipient_hidden_at timestamptz,
    retracted_at timestamptz,
    idempotency_key uuid NOT NULL,
    payload_fingerprint bytea NOT NULL,
    CONSTRAINT posts_distinct_participants_check CHECK (sender_id <> recipient_id),
    CONSTRAINT posts_content_required_check CHECK (note IS NOT NULL OR media_id IS NOT NULL),
    CONSTRAINT posts_note_check CHECK (
        note IS NULL OR (char_length(note) BETWEEN 1 AND 2000 AND note ~ '[^[:space:]]')
    ),
    CONSTRAINT posts_idempotency_key_unique UNIQUE (sender_id, idempotency_key),
    CONSTRAINT posts_media_unique UNIQUE (media_id),
    CONSTRAINT posts_payload_fingerprint_length_check CHECK (octet_length(payload_fingerprint) = 32),
    CONSTRAINT posts_hidden_after_created_check CHECK (recipient_hidden_at IS NULL OR recipient_hidden_at >= created_at),
    CONSTRAINT posts_retracted_after_created_check CHECK (retracted_at IS NULL OR retracted_at >= created_at)
);

CREATE INDEX posts_received_feed_idx ON posts (recipient_id, created_at DESC, id DESC);
CREATE INDEX posts_sent_feed_idx ON posts (sender_id, created_at DESC, id DESC);
-- Lets cleanup read only expired posts, oldest first.
CREATE INDEX posts_created_at_idx ON posts (created_at);
