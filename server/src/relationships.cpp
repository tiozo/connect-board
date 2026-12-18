#include "relationships.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QString>

namespace {

QJsonObject accountSummary(const QString& id, const QString& displayName) {
    QJsonObject summary;
    summary.insert(QStringLiteral("id"), id);
    summary.insert(QStringLiteral("displayName"), displayName);
    return summary;
}

QJsonObject invitationJson(
    const QString& id,
    const QString& code,
    const QString& inviterId,
    const QString& inviterDisplayName,
    const QString& createdAt,
    const QString& expiresAt) {
    QJsonObject invitation;
    invitation.insert(QStringLiteral("id"), id);
    invitation.insert(QStringLiteral("code"), code);
    invitation.insert(QStringLiteral("inviter"), accountSummary(inviterId, inviterDisplayName));
    invitation.insert(QStringLiteral("status"), QStringLiteral("active"));
    invitation.insert(QStringLiteral("createdAt"), createdAt);
    invitation.insert(QStringLiteral("expiresAt"), expiresAt);
    return invitation;
}

QString generateInvitationCode() {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    QString code = QStringLiteral("CB-");
    for (int index = 0; index < 16; ++index) {
        const int pick = QRandomGenerator::system()->bounded(static_cast<int>(sizeof(alphabet) - 1));
        code.append(QLatin1Char(alphabet[pick]));
    }
    return code;
}

ApiResult invitationUnavailable() {
    return errorResult(410, QStringLiteral("invitation_unavailable"), QStringLiteral("This invitation is no longer available."));
}

ApiResult blockedPair() {
    return errorResult(403, QStringLiteral("blocked"), QStringLiteral("This action is unavailable while either account has blocked the other."));
}

ApiResult alreadyFriends() {
    return errorResult(409, QStringLiteral("already_friends"), QStringLiteral("These accounts are already friends."));
}

bool isTrue(const QString& value) {
    return value == QStringLiteral("t");
}

bool blockExists(PgConnection& connection, const QString& firstId, const QString& secondId, bool* ok) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM blocks WHERE (blocker_id = $1::uuid AND blocked_id = $2::uuid) OR (blocker_id = $2::uuid AND blocked_id = $1::uuid) LIMIT 1"),
        {firstId.toUtf8(), secondId.toUtf8()});
    *ok = result.ok();
    return result.ok() && result.rows() > 0;
}

}

ApiResult createInvitation(PgConnection& connection, const Account& caller) {
    PgResult inserted;
    for (int attempt = 0; attempt < 5; ++attempt) {
        const QString code = generateInvitationCode();
        inserted = connection.execParams(
            QByteArrayLiteral("INSERT INTO invitations (code, inviter_id) VALUES ($1, $2::uuid) RETURNING id::text, code, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"),
            {code.toUtf8(), caller.id.toUtf8()});
        if (inserted.ok()) {
            break;
        }
        if (inserted.sqlState() != QStringLiteral("23505")) {
            return internalErrorResult();
        }
    }
    if (!inserted.ok()) {
        return internalErrorResult();
    }

    return jsonResult(
        201,
        invitationJson(
            inserted.value(0, 0),
            inserted.value(0, 1),
            caller.id,
            caller.displayName,
            inserted.value(0, 2),
            inserted.value(0, 3)));
}

ApiResult listInvitations(PgConnection& connection, const Account& caller) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT id::text, code, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM invitations WHERE inviter_id = $1::uuid AND accepted_at IS NULL AND canceled_at IS NULL AND expires_at > now() ORDER BY created_at DESC, id DESC"),
        {caller.id.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }

    QJsonArray items;
    for (int row = 0; row < result.rows(); ++row) {
        items.append(invitationJson(
            result.value(row, 0),
            result.value(row, 1),
            caller.id,
            caller.displayName,
            result.value(row, 2),
            result.value(row, 3)));
    }
    QJsonObject body;
    body.insert(QStringLiteral("items"), items);
    return jsonResult(200, body);
}

ApiResult previewInvitation(PgConnection& connection, const Account& caller, const QString& code) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT i.inviter_id::text, a.display_name, to_char(i.expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), i.accepted_at IS NOT NULL, i.canceled_at IS NOT NULL, i.expires_at <= now(), a.deleted_at IS NOT NULL FROM invitations i JOIN accounts a ON a.id = i.inviter_id WHERE i.code = $1"),
        {code.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }
    if (result.rows() != 1) {
        return invitationUnavailable();
    }
    if (isTrue(result.value(0, 3))
        || isTrue(result.value(0, 4))
        || isTrue(result.value(0, 5))
        || isTrue(result.value(0, 6))) {
        return invitationUnavailable();
    }

    const QString inviterId = result.value(0, 0);
    const QString inviterDisplayName = result.value(0, 1);
    bool blockOk = false;
    if (blockExists(connection, caller.id, inviterId, &blockOk)) {
        return blockedPair();
    }
    if (!blockOk) {
        return internalErrorResult();
    }

    QJsonObject body;
    body.insert(QStringLiteral("inviter"), accountSummary(inviterId, inviterDisplayName));
    body.insert(QStringLiteral("expiresAt"), result.value(0, 2));
    return jsonResult(200, body);
}

namespace {

// Leaves the transaction open; anything but 201 must be rolled back.
ApiResult redeemInvitation(PgConnection& connection, const Account& caller, const QString& code, bool joining) {
    PgResult invitation = connection.execParams(
        QByteArrayLiteral("SELECT i.id::text, i.inviter_id::text, a.display_name, a.deleted_at IS NOT NULL, i.accepted_at IS NOT NULL, i.canceled_at IS NOT NULL "
                          "FROM invitations i LEFT JOIN accounts a ON a.id = i.inviter_id "
                          "WHERE i.code = $1 AND i.expires_at > statement_timestamp() FOR UPDATE OF i"),
        {code.toUtf8()});
    if (!invitation.ok()) {
        return internalErrorResult();
    }
    if (invitation.rows() != 1) {
        return invitationUnavailable();
    }

    const QString invitationId = invitation.value(0, 0);
    const QString inviterId = invitation.value(0, 1);
    const QString inviterDisplayName = invitation.value(0, 2);
    if (isTrue(invitation.value(0, 3))
        || isTrue(invitation.value(0, 4))
        || isTrue(invitation.value(0, 5))) {
        return invitationUnavailable();
    }
    const bool madeOnServer = inviterId.isEmpty();
    if (madeOnServer && !joining) {
        return invitationUnavailable();
    }

    if (!madeOnServer) {
        if (caller.id.compare(inviterId, Qt::CaseInsensitive) == 0) {
            return errorResult(422, QStringLiteral("self_invite"), QStringLiteral("You cannot accept your own invitation."));
        }

        bool blockOk = false;
        if (blockExists(connection, caller.id, inviterId, &blockOk)) {
            return blockedPair();
        }
        if (!blockOk) {
            return internalErrorResult();
        }

        PgResult existing = connection.execParams(
            QByteArrayLiteral("SELECT 1 FROM friendships WHERE account_low = LEAST($1::uuid, $2::uuid) AND account_high = GREATEST($1::uuid, $2::uuid)"),
            {caller.id.toUtf8(), inviterId.toUtf8()});
        if (!existing.ok()) {
            return internalErrorResult();
        }
        if (existing.rows() > 0) {
            return alreadyFriends();
        }
    }

    // The initial filter rejects stale codes before pair checks, but the lock may have waited.
    PgResult updated = connection.execParams(
        QByteArrayLiteral("WITH decision AS MATERIALIZED (SELECT clock_timestamp() AS instant) "
                          "UPDATE invitations SET acceptor_id = $1::uuid, accepted_at = decision.instant "
                          "FROM decision WHERE id = $2::uuid AND accepted_at IS NULL AND canceled_at IS NULL "
                          "AND expires_at > decision.instant RETURNING id"),
        {caller.id.toUtf8(), invitationId.toUtf8()});
    if (!updated.ok()) {
        return internalErrorResult();
    }
    if (updated.rows() != 1) {
        return invitationUnavailable();
    }

    if (madeOnServer) {
        return jsonResult(201, {});
    }

    PgResult friendship = connection.execParams(
        QByteArrayLiteral("INSERT INTO friendships (account_low, account_high) VALUES (LEAST($1::uuid, $2::uuid), GREATEST($1::uuid, $2::uuid)) RETURNING id::text, to_char(friends_since AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"),
        {caller.id.toUtf8(), inviterId.toUtf8()});
    if (!friendship.ok()) {
        if (friendship.sqlState() == QStringLiteral("23505")) {
            return alreadyFriends();
        }
        return internalErrorResult();
    }

    QJsonObject body;
    body.insert(QStringLiteral("id"), friendship.value(0, 0));
    body.insert(QStringLiteral("friend"), accountSummary(inviterId, inviterDisplayName));
    body.insert(QStringLiteral("friendsSince"), friendship.value(0, 1));
    return jsonResult(201, body);
}

}

ApiResult acceptInvitation(PgConnection& connection, const Account& caller, const QString& code) {
    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }
    const ApiResult result = redeemInvitation(connection, caller, code, false);
    if (result.status != 201) {
        transaction.rollback();
        return result;
    }
    return transaction.commit() ? result : internalErrorResult();
}

ApiResult redeemInvitationToJoin(PgConnection& connection, const Account& joiner, const QString& code) {
    return redeemInvitation(connection, joiner, code, true);
}

QString createServerInvitation(PgConnection& connection) {
    PgResult created = connection.execParams(
        QByteArrayLiteral("INSERT INTO invitations (code) VALUES ($1) RETURNING code"),
        {generateInvitationCode().toUtf8()});
    return created.ok() && created.rows() == 1 ? created.value(0, 0) : QString();
}

ApiResult cancelInvitation(PgConnection& connection, const Account& caller, const QString& invitationId) {
    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }

    PgResult selected = connection.execParams(
        QByteArrayLiteral("SELECT accepted_at IS NOT NULL, canceled_at IS NOT NULL FROM invitations WHERE id = $1::uuid AND inviter_id = $2::uuid FOR UPDATE"),
        {invitationId.toUtf8(), caller.id.toUtf8()});
    if (!selected.ok()) {
        return internalErrorResult();
    }
    if (selected.rows() != 1) {
        transaction.rollback();
        return errorResult(404, QStringLiteral("invitation_not_found"), QStringLiteral("Invitation not found."));
    }
    if (isTrue(selected.value(0, 0))) {
        transaction.rollback();
        return errorResult(409, QStringLiteral("invitation_not_cancelable"), QStringLiteral("An accepted invitation cannot be canceled."));
    }

    if (!isTrue(selected.value(0, 1))) {
        PgResult updated = connection.execParams(
            QByteArrayLiteral("UPDATE invitations SET canceled_at = now() WHERE id = $1::uuid"),
            {invitationId.toUtf8()});
        if (!updated.ok()) {
            return internalErrorResult();
        }
    }

    if (!transaction.commit()) {
        return internalErrorResult();
    }
    return noContentResult();
}

ApiResult listFriends(PgConnection& connection, const Account& caller) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT f.id::text, other.id::text, other.display_name, to_char(f.friends_since AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM friendships f JOIN accounts other ON other.id = CASE WHEN f.account_low = $1::uuid THEN f.account_high ELSE f.account_low END WHERE (f.account_low = $1::uuid OR f.account_high = $1::uuid) AND other.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = $1::uuid AND b.blocked_id = other.id) OR (b.blocker_id = other.id AND b.blocked_id = $1::uuid)) ORDER BY f.friends_since DESC, f.id DESC"),
        {caller.id.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }

    QJsonArray items;
    for (int row = 0; row < result.rows(); ++row) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), result.value(row, 0));
        item.insert(QStringLiteral("friend"), accountSummary(result.value(row, 1), result.value(row, 2)));
        item.insert(QStringLiteral("friendsSince"), result.value(row, 3));
        items.append(item);
    }
    QJsonObject body;
    body.insert(QStringLiteral("items"), items);
    return jsonResult(200, body);
}

ApiResult removeFriend(PgConnection& connection, const Account& caller, const QString& accountId) {
    if (caller.id.compare(accountId, Qt::CaseInsensitive) == 0) {
        return noContentResult();
    }
    PgResult result = connection.execParams(
        QByteArrayLiteral("DELETE FROM friendships WHERE account_low = LEAST($1::uuid, $2::uuid) AND account_high = GREATEST($1::uuid, $2::uuid)"),
        {caller.id.toUtf8(), accountId.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }
    return noContentResult();
}

ApiResult listBlocks(PgConnection& connection, const Account& caller) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT a.id::text, a.display_name, to_char(b.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM blocks b JOIN accounts a ON a.id = b.blocked_id WHERE b.blocker_id = $1::uuid AND a.deleted_at IS NULL ORDER BY b.created_at DESC, b.blocked_id DESC"),
        {caller.id.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }

    QJsonArray items;
    for (int row = 0; row < result.rows(); ++row) {
        QJsonObject item;
        item.insert(QStringLiteral("account"), accountSummary(result.value(row, 0), result.value(row, 1)));
        item.insert(QStringLiteral("blockedAt"), result.value(row, 2));
        items.append(item);
    }
    QJsonObject body;
    body.insert(QStringLiteral("items"), items);
    return jsonResult(200, body);
}

ApiResult blockAccount(PgConnection& connection, const Account& caller, const QString& accountId) {
    if (caller.id.compare(accountId, Qt::CaseInsensitive) == 0) {
        return errorResult(422, QStringLiteral("self_block"), QStringLiteral("You cannot block yourself."));
    }

    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }

    PgResult accounts = connection.execParams(
        QByteArrayLiteral("SELECT id::text, deleted_at IS NOT NULL FROM accounts WHERE id IN ($1::uuid, $2::uuid) ORDER BY id FOR UPDATE"),
        {caller.id.toUtf8(), accountId.toUtf8()});
    if (!accounts.ok()) {
        return internalErrorResult();
    }

    bool targetFound = false;
    bool targetDeleted = false;
    for (int row = 0; row < accounts.rows(); ++row) {
        if (accounts.value(row, 0).compare(accountId, Qt::CaseInsensitive) == 0) {
            targetFound = true;
            targetDeleted = isTrue(accounts.value(row, 1));
        }
    }
    if (!targetFound || targetDeleted) {
        transaction.rollback();
        return errorResult(404, QStringLiteral("account_not_found"), QStringLiteral("Account not found."));
    }

    PgResult inserted = connection.execParams(
        QByteArrayLiteral("INSERT INTO blocks (blocker_id, blocked_id) VALUES ($1::uuid, $2::uuid) ON CONFLICT (blocker_id, blocked_id) DO NOTHING"),
        {caller.id.toUtf8(), accountId.toUtf8()});
    if (!inserted.ok()) {
        return internalErrorResult();
    }

    PgResult removed = connection.execParams(
        QByteArrayLiteral("DELETE FROM friendships WHERE account_low = LEAST($1::uuid, $2::uuid) AND account_high = GREATEST($1::uuid, $2::uuid)"),
        {caller.id.toUtf8(), accountId.toUtf8()});
    if (!removed.ok()) {
        return internalErrorResult();
    }

    if (!transaction.commit()) {
        return internalErrorResult();
    }
    return noContentResult();
}

ApiResult unblockAccount(PgConnection& connection, const Account& caller, const QString& accountId) {
    PgResult result = connection.execParams(
        QByteArrayLiteral("DELETE FROM blocks WHERE blocker_id = $1::uuid AND blocked_id = $2::uuid"),
        {caller.id.toUtf8(), accountId.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }
    return noContentResult();
}

bool canSendNow(PgConnection& connection, const QString& senderId, const QString& recipientId) {
    if (senderId.compare(recipientId, Qt::CaseInsensitive) == 0) {
        return false;
    }
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM friendships f WHERE f.account_low = LEAST($1::uuid, $2::uuid) AND f.account_high = GREATEST($1::uuid, $2::uuid) AND EXISTS (SELECT 1 FROM accounts a WHERE a.id = $1::uuid AND a.deleted_at IS NULL) AND EXISTS (SELECT 1 FROM accounts a WHERE a.id = $2::uuid AND a.deleted_at IS NULL) AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = $1::uuid AND b.blocked_id = $2::uuid) OR (b.blocker_id = $2::uuid AND b.blocked_id = $1::uuid))"),
        {senderId.toUtf8(), recipientId.toUtf8()});
    return result.ok() && result.rows() > 0;
}

bool lockAndAuthorizeSend(PgConnection& connection, const QString& senderId, const QString& recipientId) {
    if (senderId.compare(recipientId, Qt::CaseInsensitive) == 0) {
        return false;
    }

    PgResult accounts = connection.execParams(
        QByteArrayLiteral("SELECT id FROM accounts WHERE id IN ($1::uuid, $2::uuid) AND deleted_at IS NULL ORDER BY id FOR SHARE"),
        {senderId.toUtf8(), recipientId.toUtf8()});
    if (!accounts.ok() || accounts.rows() != 2) {
        return false;
    }

    PgResult friendship = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM friendships WHERE account_low = LEAST($1::uuid, $2::uuid) AND account_high = GREATEST($1::uuid, $2::uuid) FOR SHARE"),
        {senderId.toUtf8(), recipientId.toUtf8()});
    if (!friendship.ok() || friendship.rows() != 1) {
        return false;
    }

    PgResult blocks = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM blocks WHERE (blocker_id = $1::uuid AND blocked_id = $2::uuid) OR (blocker_id = $2::uuid AND blocked_id = $1::uuid) LIMIT 1"),
        {senderId.toUtf8(), recipientId.toUtf8()});
    return blocks.ok() && blocks.rows() == 0;
}
