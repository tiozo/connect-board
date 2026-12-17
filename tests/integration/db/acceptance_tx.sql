CREATE OR REPLACE FUNCTION accept_invitation(
    p_code text,
    p_acceptor uuid
)
RETURNS uuid
LANGUAGE plpgsql
AS $fn$
DECLARE
    v_inv invitations%ROWTYPE;
    v_low uuid;
    v_high uuid;
    v_friendship_id uuid;
    v_instant timestamptz;
BEGIN
    SELECT * INTO v_inv
    FROM invitations
    WHERE code = p_code AND expires_at > statement_timestamp()
    FOR UPDATE;

    IF NOT FOUND THEN
        RAISE EXCEPTION 'invitation_unavailable' USING ERRCODE = 'P0001';
    END IF;

    IF v_inv.accepted_at IS NOT NULL
       OR v_inv.canceled_at IS NOT NULL THEN
        RAISE EXCEPTION 'invitation_unavailable' USING ERRCODE = 'P0001';
    END IF;

    IF p_acceptor = v_inv.inviter_id THEN
        RAISE EXCEPTION 'self_invite' USING ERRCODE = 'P0001';
    END IF;

    IF NOT EXISTS (
        SELECT 1 FROM accounts
        WHERE id = p_acceptor AND deleted_at IS NULL
    ) THEN
        RAISE EXCEPTION 'invitation_unavailable' USING ERRCODE = 'P0001';
    END IF;

    IF NOT EXISTS (
        SELECT 1 FROM accounts
        WHERE id = v_inv.inviter_id AND deleted_at IS NULL
    ) THEN
        RAISE EXCEPTION 'invitation_unavailable' USING ERRCODE = 'P0001';
    END IF;

    IF EXISTS (
        SELECT 1 FROM blocks
        WHERE (blocker_id = p_acceptor AND blocked_id = v_inv.inviter_id)
           OR (blocker_id = v_inv.inviter_id AND blocked_id = p_acceptor)
    ) THEN
        RAISE EXCEPTION 'blocked' USING ERRCODE = 'P0001';
    END IF;

    IF v_inv.inviter_id < p_acceptor THEN
        v_low := v_inv.inviter_id;
        v_high := p_acceptor;
    ELSE
        v_low := p_acceptor;
        v_high := v_inv.inviter_id;
    END IF;

    IF EXISTS (
        SELECT 1 FROM friendships
        WHERE account_low = v_low AND account_high = v_high
    ) THEN
        RAISE EXCEPTION 'already_friends' USING ERRCODE = 'P0001';
    END IF;

    v_instant := clock_timestamp();
    UPDATE invitations
    SET acceptor_id = p_acceptor,
        accepted_at = v_instant
    WHERE id = v_inv.id
      AND accepted_at IS NULL
      AND canceled_at IS NULL
      AND expires_at > v_instant;

    IF NOT FOUND THEN
        RAISE EXCEPTION 'invitation_unavailable' USING ERRCODE = 'P0001';
    END IF;

    INSERT INTO friendships (account_low, account_high)
    VALUES (v_low, v_high)
    ON CONFLICT (account_low, account_high) DO NOTHING
    RETURNING id INTO v_friendship_id;

    IF NOT FOUND THEN
        RAISE EXCEPTION 'already_friends' USING ERRCODE = 'P0001';
    END IF;

    RETURN v_friendship_id;
END;
$fn$;
