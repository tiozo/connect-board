#include "account.h"

ApiResult deleteAccount(PgConnection& connection, const Account& caller) {
    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }

    PgResult locked = connection.execParams(
        QByteArrayLiteral("SELECT id FROM accounts WHERE id = $1::uuid AND deleted_at IS NULL FOR UPDATE"),
        {caller.id.toUtf8()});
    if (!locked.ok()) {
        return internalErrorResult();
    }
    if (locked.rows() != 1) {
        transaction.rollback();
        return unauthorizedResult();
    }

    // The row stays because other records refer to it, but nothing personal is kept.
    PgResult updated = connection.execParams(
        QByteArrayLiteral("UPDATE accounts SET deleted_at = now(), display_name = 'Deleted account' WHERE id = $1::uuid"),
        {caller.id.toUtf8()});
    if (!updated.ok()) {
        return internalErrorResult();
    }

    PgResult login = connection.execParams(
        QByteArrayLiteral("WITH ended AS (DELETE FROM sessions WHERE account_id = $1::uuid) DELETE FROM credentials WHERE account_id = $1::uuid"),
        {caller.id.toUtf8()});
    if (!login.ok()) {
        return internalErrorResult();
    }

    PgResult canceled = connection.execParams(
        QByteArrayLiteral("UPDATE invitations SET canceled_at = now() WHERE inviter_id = $1::uuid AND accepted_at IS NULL AND canceled_at IS NULL"),
        {caller.id.toUtf8()});
    if (!canceled.ok()) {
        return internalErrorResult();
    }

    PgResult friendships = connection.execParams(
        QByteArrayLiteral("DELETE FROM friendships WHERE account_low = $1::uuid OR account_high = $1::uuid"),
        {caller.id.toUtf8()});
    if (!friendships.ok()) {
        return internalErrorResult();
    }

    PgResult media = connection.execParams(
        QByteArrayLiteral("UPDATE media SET purge_requested_at = COALESCE(purge_requested_at, now()) WHERE purged_at IS NULL AND id IN (SELECT media_id FROM posts WHERE (sender_id = $1::uuid OR recipient_id = $1::uuid) AND media_id IS NOT NULL)"),
        {caller.id.toUtf8()});
    if (!media.ok()) {
        return internalErrorResult();
    }

    PgResult jobs = connection.execParams(
        QByteArrayLiteral("INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at) SELECT p.media_id, 'account_deleted', now(), now() + interval '24 hours' FROM posts p WHERE (p.sender_id = $1::uuid OR p.recipient_id = $1::uuid) AND p.media_id IS NOT NULL AND EXISTS (SELECT 1 FROM media m WHERE m.id = p.media_id AND m.purged_at IS NULL) GROUP BY p.media_id ON CONFLICT DO NOTHING"),
        {caller.id.toUtf8()});
    if (!jobs.ok()) {
        return internalErrorResult();
    }

    if (!transaction.commit()) {
        return internalErrorResult();
    }
    return noContentResult();
}
