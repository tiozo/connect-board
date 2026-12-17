#include "posts.h"

#include "relationships.h"
#include "retention.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QString>

#include <string>
#include <utility>

namespace {

constexpr int kPostColumnCount = 17;

bool isValidUuid(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    return pattern.match(value).hasMatch();
}

bool isTrue(const QString& value) {
    return value == QStringLiteral("t");
}

QByteArray postSelect(const QByteArray& extraSelect, const QByteArray& tail) {
    QByteArray columns = QByteArrayLiteral("p.id::text, s.id::text, s.display_name, r.id::text, r.display_name, p.note IS NOT NULL, COALESCE(p.note, ''), to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.US\"Z\"'), m.id IS NOT NULL, COALESCE(m.kind, ''), COALESCE(m.content_type, ''), COALESCE(m.size_bytes, 0), COALESCE(m.width, 0), COALESCE(m.height, 0), COALESCE(m.frame_count, 0), to_char((p.created_at + interval '24 hours') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')");
    if (!extraSelect.isEmpty()) {
        columns += QByteArrayLiteral(", ") + extraSelect;
    }
    return QByteArrayLiteral("SELECT ") + columns
        + QByteArrayLiteral(" FROM posts p JOIN accounts s ON s.id = p.sender_id JOIN accounts r ON r.id = p.recipient_id LEFT JOIN media m ON m.id = p.media_id ")
        + tail;
}

QJsonObject accountSummary(const QString& id, const QString& displayName) {
    QJsonObject summary;
    summary.insert(QStringLiteral("id"), id);
    summary.insert(QStringLiteral("displayName"), displayName);
    return summary;
}

struct PostRow {
    QString id;
    QString senderId;
    QString senderName;
    QString recipientId;
    QString recipientName;
    bool hasNote = false;
    QString note;
    QString createdAt;
    QString createdAtPrecise;
    QString expiresAt;
    bool hasMedia = false;
    QString mediaKind;
    QString mediaContentType;
    int mediaSizeBytes = 0;
    int mediaWidth = 0;
    int mediaHeight = 0;
    int mediaFrameCount = 0;
};

PostRow postRow(const PgResult& result, int row) {
    PostRow value;
    value.id = result.value(row, 0);
    value.senderId = result.value(row, 1);
    value.senderName = result.value(row, 2);
    value.recipientId = result.value(row, 3);
    value.recipientName = result.value(row, 4);
    value.hasNote = isTrue(result.value(row, 5));
    value.note = result.value(row, 6);
    value.createdAt = result.value(row, 7);
    value.createdAtPrecise = result.value(row, 8);
    value.hasMedia = isTrue(result.value(row, 9));
    value.mediaKind = result.value(row, 10);
    value.mediaContentType = result.value(row, 11);
    value.mediaSizeBytes = result.value(row, 12).toInt();
    value.mediaWidth = result.value(row, 13).toInt();
    value.mediaHeight = result.value(row, 14).toInt();
    value.mediaFrameCount = result.value(row, 15).toInt();
    value.expiresAt = result.value(row, 16);
    return value;
}

QJsonValue mediaValue(const PostRow& row) {
    if (!row.hasMedia) {
        return QJsonValue(QJsonValue::Null);
    }
    QJsonObject media;
    media.insert(QStringLiteral("kind"), row.mediaKind);
    media.insert(QStringLiteral("contentType"), row.mediaContentType);
    media.insert(QStringLiteral("sizeBytes"), row.mediaSizeBytes);
    media.insert(QStringLiteral("width"), row.mediaWidth);
    media.insert(QStringLiteral("height"), row.mediaHeight);
    media.insert(QStringLiteral("frameCount"), row.mediaFrameCount);
    media.insert(QStringLiteral("previewPath"), QStringLiteral("/v1/posts/%1/preview").arg(row.id));
    media.insert(QStringLiteral("mediaPath"), QStringLiteral("/v1/posts/%1/media").arg(row.id));
    return media;
}

QJsonValue notePreviewValue(const PostRow& row) {
    if (!row.hasNote) {
        return QJsonValue(QJsonValue::Null);
    }
    std::u32string note = row.note.toStdU32String();
    if (note.size() > 160) {
        note.resize(160);
        return QString::fromUcs4(note.data(), static_cast<qsizetype>(note.size()));
    }
    return row.note;
}

QJsonObject postJson(const PostRow& row) {
    QJsonObject post;
    post.insert(QStringLiteral("id"), row.id);
    post.insert(QStringLiteral("sender"), accountSummary(row.senderId, row.senderName));
    post.insert(QStringLiteral("recipient"), accountSummary(row.recipientId, row.recipientName));
    post.insert(QStringLiteral("note"), row.hasNote ? QJsonValue(row.note) : QJsonValue(QJsonValue::Null));
    post.insert(QStringLiteral("createdAt"), row.createdAt);
    post.insert(QStringLiteral("expiresAt"), row.expiresAt);
    post.insert(QStringLiteral("media"), mediaValue(row));
    return post;
}

void addLengthPrefixed(QCryptographicHash& hash, const QByteArray& data) {
    const quint32 length = static_cast<quint32>(data.size());
    QByteArray lengthBytes(4, '\0');
    lengthBytes[0] = static_cast<char>((length >> 24) & 0xff);
    lengthBytes[1] = static_cast<char>((length >> 16) & 0xff);
    lengthBytes[2] = static_cast<char>((length >> 8) & 0xff);
    lengthBytes[3] = static_cast<char>(length & 0xff);
    hash.addData(lengthBytes);
    hash.addData(data);
}

QString payloadFingerprint(const SendPostInput& input) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    addLengthPrefixed(hash, QByteArrayLiteral("connect-board.post.v1"));
    addLengthPrefixed(hash, input.recipientId.toLower().toUtf8());
    addLengthPrefixed(hash, input.note.has_value() ? QByteArrayLiteral("1") : QByteArrayLiteral("0"));
    if (input.note.has_value()) {
        addLengthPrefixed(hash, input.note->toUtf8());
    }
    addLengthPrefixed(hash, input.hasAttachment ? QByteArrayLiteral("1") : QByteArrayLiteral("0"));
    if (input.hasAttachment) {
        addLengthPrefixed(hash, input.attachmentBytes);
    }
    return QString::fromLatin1(hash.result().toHex());
}

ApiResult friendshipRequired() {
    return errorResult(403, QStringLiteral("friendship_required"), QStringLiteral("A current mutual friendship is required to send."));
}

// Returns the refusal when one more post of this size would pass the sender's 24-hour limit.
// Retracted and hidden posts still count until they expire.
std::optional<ApiResult> sendingLimitReached(
    PgConnection& connection,
    const Account& caller,
    const SendLimits& limits,
    qint64 mediaBytes) {
    PgResult used = connection.execParams(
        QByteArrayLiteral("SELECT count(*), COALESCE(sum(m.size_bytes), 0), COALESCE(ceil(EXTRACT(EPOCH FROM min(p.created_at) + interval '24 hours' - now())), 1)::int FROM posts p LEFT JOIN media m ON m.id = p.media_id WHERE p.sender_id = $1::uuid AND ") + kPostIsLive,
        {caller.id.toUtf8()});
    if (!used.ok() || used.rows() != 1) {
        return internalErrorResult();
    }
    const bool tooMany = used.value(0, 0).toLongLong() >= limits.posts;
    if (!tooMany && used.value(0, 1).toLongLong() + mediaBytes <= limits.mediaBytes) {
        return std::nullopt;
    }
    ApiResult result = errorResult(429, QStringLiteral("rate_limited"), tooMany
        ? QStringLiteral("You have reached the limit for posts sent in 24 hours. Try again later.")
        : QStringLiteral("You have reached the limit for pictures sent in 24 hours. Try again later."));
    result.headers.append({QByteArrayLiteral("Retry-After"), used.value(0, 2).toLatin1()});
    return result;
}

ApiResult idempotencyConflict(const QString& key) {
    ApiResult result = errorResult(409, QStringLiteral("idempotency_conflict"), QStringLiteral("Idempotency-Key was already used with different request content."));
    result.body.insert(QStringLiteral("idempotencyKey"), key);
    return result;
}

ApiResult postNotFound() {
    return errorResult(404, QStringLiteral("post_not_found"), QStringLiteral("Post not found."));
}

ApiResult invalidCursor() {
    return errorResult(400, QStringLiteral("invalid_cursor"), QStringLiteral("The pagination cursor is invalid for this list."));
}

ApiResult sendResult(const PostRow& row, int status, bool replayed) {
    ApiResult result = jsonResult(status, postJson(row));
    result.headers.append({QByteArrayLiteral("Location"), QByteArrayLiteral("/v1/posts/") + row.id.toLatin1()});
    result.headers.append({QByteArrayLiteral("Idempotency-Replayed"), replayed ? QByteArrayLiteral("true") : QByteArrayLiteral("false")});
    return result;
}

ApiResult replayFromExisting(
    PgConnection& connection,
    const Account& caller,
    const QString& key,
    const QString& fingerprint) {
    PgResult existing = connection.execParams(
        postSelect(
            QByteArrayLiteral("encode(p.payload_fingerprint, 'hex')"),
            QByteArrayLiteral("WHERE p.sender_id = $1::uuid AND p.idempotency_key = $2::uuid")),
        {caller.id.toUtf8(), key.toUtf8()});
    if (!existing.ok() || existing.rows() != 1) {
        return internalErrorResult();
    }
    if (existing.value(0, kPostColumnCount) != fingerprint) {
        return idempotencyConflict(key);
    }
    return sendResult(postRow(existing, 0), 200, true);
}

ApiResult listPosts(
    PgConnection& connection,
    const Account& caller,
    bool sent,
    int limit,
    const QString& cursor,
    const CursorCodec& cursorCodec) {
    const QString scope = sent ? QStringLiteral("sent") : QStringLiteral("received");
    std::optional<CursorPosition> position;
    if (!cursor.isEmpty()) {
        position = cursorCodec.decode(cursor, scope, caller.id);
        if (!position) {
            return invalidCursor();
        }
    }

    QByteArray tail;
    if (sent) {
        tail = QByteArrayLiteral("WHERE p.sender_id = $1::uuid AND p.retracted_at IS NULL AND s.deleted_at IS NULL AND r.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id))");
    } else {
        tail = QByteArrayLiteral("WHERE p.recipient_id = $1::uuid AND p.recipient_hidden_at IS NULL AND p.retracted_at IS NULL AND s.deleted_at IS NULL AND r.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id))");
    }

    tail += QByteArrayLiteral(" AND ") + kPostIsLive;

    std::vector<PgParam> params;
    params.push_back(caller.id.toUtf8());
    if (position) {
        tail += QByteArrayLiteral(" AND (p.created_at, p.id) < ($2::timestamptz, $3::uuid) ORDER BY p.created_at DESC, p.id DESC LIMIT $4::int");
        params.push_back(position->timestamp.toUtf8());
        params.push_back(position->postId.toUtf8());
        params.push_back(QByteArray::number(limit + 1));
    } else {
        tail += QByteArrayLiteral(" ORDER BY p.created_at DESC, p.id DESC LIMIT $2::int");
        params.push_back(QByteArray::number(limit + 1));
    }

    PgResult result = connection.execParams(postSelect(QByteArray(), tail), params);
    if (!result.ok()) {
        return internalErrorResult();
    }

    const int itemCount = result.rows() > limit ? limit : result.rows();
    QJsonArray items;
    for (int row = 0; row < itemCount; ++row) {
        const PostRow value = postRow(result, row);
        QJsonObject item;
        item.insert(QStringLiteral("id"), value.id);
        if (sent) {
            item.insert(QStringLiteral("recipient"), accountSummary(value.recipientId, value.recipientName));
        } else {
            item.insert(QStringLiteral("sender"), accountSummary(value.senderId, value.senderName));
        }
        item.insert(QStringLiteral("createdAt"), value.createdAt);
        item.insert(QStringLiteral("expiresAt"), value.expiresAt);
        item.insert(QStringLiteral("notePreview"), notePreviewValue(value));
        item.insert(QStringLiteral("media"), mediaValue(value));
        items.append(item);
    }

    QJsonValue nextCursorValue(QJsonValue::Null);
    if (result.rows() > limit && itemCount > 0) {
        const PostRow last = postRow(result, itemCount - 1);
        nextCursorValue = cursorCodec.encode(scope, caller.id, last.createdAtPrecise, last.id);
    }

    QJsonObject body;
    body.insert(QStringLiteral("items"), items);
    body.insert(QStringLiteral("nextCursor"), nextCursorValue);
    return jsonResult(200, body);
}

struct MediaResource {
    bool accessible = false;
    bool hasMedia = false;
    QString contentType;
    QString storageKey;
    QString previewStorageKey;
};

MediaResource loadMediaResource(PgConnection& connection, const Account& caller, const QString& postId) {
    MediaResource resource;
    if (!isValidUuid(postId)) {
        return resource;
    }
    PgResult result = connection.execParams(
        QByteArrayLiteral("SELECT p.sender_id::text, p.recipient_id::text, p.recipient_hidden_at IS NOT NULL, p.retracted_at IS NOT NULL, s.deleted_at IS NOT NULL, r.deleted_at IS NOT NULL, EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id)), m.id IS NOT NULL, COALESCE(m.content_type, ''), COALESCE(m.storage_key, ''), COALESCE(m.preview_storage_key, '') FROM posts p JOIN accounts s ON s.id = p.sender_id JOIN accounts r ON r.id = p.recipient_id LEFT JOIN media m ON m.id = p.media_id WHERE p.id = $1::uuid AND ") + kPostIsLive,
        {postId.toUtf8()});
    if (!result.ok() || result.rows() != 1) {
        return resource;
    }

    const QString senderId = result.value(0, 0);
    const QString recipientId = result.value(0, 1);
    const bool hidden = isTrue(result.value(0, 2));
    const bool retracted = isTrue(result.value(0, 3));
    const bool senderDeleted = isTrue(result.value(0, 4));
    const bool recipientDeleted = isTrue(result.value(0, 5));
    const bool blocked = isTrue(result.value(0, 6));
    const bool isSender = caller.id.compare(senderId, Qt::CaseInsensitive) == 0;
    const bool isRecipient = caller.id.compare(recipientId, Qt::CaseInsensitive) == 0;
    if ((!isSender && !isRecipient) || retracted || senderDeleted || recipientDeleted || blocked) {
        return resource;
    }
    if (isRecipient && hidden) {
        return resource;
    }
    if (!isTrue(result.value(0, 7))) {
        return resource;
    }
    resource.accessible = true;
    resource.hasMedia = true;
    resource.contentType = result.value(0, 8);
    resource.storageKey = result.value(0, 9);
    resource.previewStorageKey = result.value(0, 10);
    return resource;
}

struct StoredFilesGuard {
    MediaStorage* storage = nullptr;
    QString fullKey;
    QString previewKey;
    bool active = false;

    ~StoredFilesGuard() {
        if (active && storage) {
            storage->remove(fullKey);
            storage->remove(previewKey);
        }
    }

    void release() {
        active = false;
    }
};

}

PostService::PostService(QByteArray cursorSecret, QString mediaRoot, SendLimits limits)
    : cursorCodec_(std::move(cursorSecret))
    , storage_(std::move(mediaRoot))
    , limits_(limits) {}

ApiResult PostService::createPost(PgConnection& connection, const Account& caller, const SendPostInput& input) {
    if (!isValidUuid(input.idempotencyKey)) {
        return validationError(QStringLiteral("Idempotency-Key must be a valid UUID."));
    }
    if (!isValidUuid(input.recipientId)) {
        return validationError(QStringLiteral("Recipient identifier is invalid."));
    }

    const QString key = input.idempotencyKey.toLower();
    const QString fingerprint = payloadFingerprint(input);

    PgResult existing = connection.execParams(
        postSelect(
            QByteArrayLiteral("encode(p.payload_fingerprint, 'hex')"),
            QByteArrayLiteral("WHERE p.sender_id = $1::uuid AND p.idempotency_key = $2::uuid")),
        {caller.id.toUtf8(), key.toUtf8()});
    if (!existing.ok()) {
        return internalErrorResult();
    }
    if (existing.rows() == 1) {
        if (existing.value(0, kPostColumnCount) != fingerprint) {
            return idempotencyConflict(key);
        }
        return sendResult(postRow(existing, 0), 200, true);
    }
    if (existing.rows() > 1) {
        return internalErrorResult();
    }

    if (!canSendNow(connection, caller.id, input.recipientId)) {
        return friendshipRequired();
    }

    if (input.note.has_value()) {
        const QString& note = *input.note;
        if (note.trimmed().isEmpty()) {
            return validationError(QStringLiteral("Provide a nonblank note or a valid attachment."));
        }
        if (note.toStdU32String().size() > 2000) {
            return validationError(QStringLiteral("Note must not exceed 2,000 characters."));
        }
    } else if (!input.hasAttachment) {
        return validationError(QStringLiteral("Provide a nonblank note or a valid attachment."));
    }

    // Checked before any picture work, and again below where parallel sends cannot slip past.
    if (const auto refused = sendingLimitReached(connection, caller, limits_, 0)) {
        return *refused;
    }

    ProcessedMedia processed;
    if (input.hasAttachment) {
        MediaProcessResult result = processAttachment(input.attachmentContentType, input.attachmentBytes);
        if (!result.ok) {
            return errorResult(result.errorStatus, result.errorCode, result.errorMessage);
        }
        processed = std::move(result.media);
    }

    StoredFilesGuard files{&storage_, {}, {}, false};
    if (input.hasAttachment) {
        files.fullKey = newStorageKey(QStringLiteral(".media"));
        files.previewKey = newStorageKey(QStringLiteral(".preview.jpg"));
        QString storageError;
        if (!storage_.store(processed.fullBytes, processed.previewBytes, files.fullKey, files.previewKey, &storageError)) {
            return internalErrorResult();
        }
        files.active = true;
    }

    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }

    if (!lockAndAuthorizeSend(connection, caller.id, input.recipientId)) {
        transaction.rollback();
        return friendshipRequired();
    }

    // One account's sends take turns from here to the commit.
    PgResult turn = connection.execParams(
        QByteArrayLiteral("SELECT pg_advisory_xact_lock(hashtextextended($1, 0))"),
        {QByteArrayLiteral("send:") + caller.id.toUtf8()});
    if (!turn.ok()) {
        return internalErrorResult();
    }
    if (const auto refused = sendingLimitReached(connection, caller, limits_, processed.sizeBytes)) {
        transaction.rollback();
        return *refused;
    }

    PgResult recipient = connection.execParams(
        QByteArrayLiteral("SELECT display_name FROM accounts WHERE id = $1::uuid AND deleted_at IS NULL"),
        {input.recipientId.toUtf8()});
    if (!recipient.ok()) {
        return internalErrorResult();
    }
    if (recipient.rows() != 1) {
        transaction.rollback();
        return friendshipRequired();
    }

    std::optional<QString> mediaId;
    if (input.hasAttachment) {
        PgResult insertedMedia = connection.execParams(
            QByteArrayLiteral("INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key, attached_at) VALUES ($1, $2, $3::int, $4::int, $5::int, $6::int, $7, $8, now()) RETURNING id::text"),
            {processed.kind.toUtf8(),
             processed.contentType.toUtf8(),
             QByteArray::number(processed.sizeBytes),
             QByteArray::number(processed.width),
             QByteArray::number(processed.height),
             QByteArray::number(processed.frameCount),
             files.fullKey.toUtf8(),
             files.previewKey.toUtf8()});
        if (!insertedMedia.ok() || insertedMedia.rows() != 1) {
            return internalErrorResult();
        }
        mediaId = insertedMedia.value(0, 0);
    }

    PgParam noteParam = input.note.has_value() ? PgParam(input.note->toUtf8()) : PgParam();
    PgParam mediaParam = mediaId.has_value() ? PgParam(mediaId->toUtf8()) : PgParam();
    PgResult inserted = connection.execParams(
        QByteArrayLiteral("INSERT INTO posts (sender_id, recipient_id, note, media_id, idempotency_key, payload_fingerprint) VALUES ($1::uuid, $2::uuid, $3, $4::uuid, $5::uuid, decode($6, 'hex')) RETURNING id::text, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), to_char((created_at + interval '24 hours') AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"),
        {caller.id.toUtf8(), input.recipientId.toUtf8(), noteParam, mediaParam, key.toUtf8(), fingerprint.toUtf8()});
    if (!inserted.ok()) {
        if (inserted.sqlState() == QStringLiteral("23505")) {
            transaction.rollback();
            return replayFromExisting(connection, caller, key, fingerprint);
        }
        return internalErrorResult();
    }
    if (inserted.rows() != 1) {
        return internalErrorResult();
    }

    if (!transaction.commit()) {
        return internalErrorResult();
    }
    files.release();

    PostRow row;
    row.id = inserted.value(0, 0);
    row.senderId = caller.id;
    row.senderName = caller.displayName;
    row.recipientId = input.recipientId.toLower();
    row.recipientName = recipient.value(0, 0);
    row.hasNote = input.note.has_value();
    row.note = input.note.value_or(QString());
    row.createdAt = inserted.value(0, 1);
    row.expiresAt = inserted.value(0, 2);
    if (input.hasAttachment) {
        row.hasMedia = true;
        row.mediaKind = processed.kind;
        row.mediaContentType = processed.contentType;
        row.mediaSizeBytes = processed.sizeBytes;
        row.mediaWidth = processed.width;
        row.mediaHeight = processed.height;
        row.mediaFrameCount = processed.frameCount;
    }
    return sendResult(row, 201, false);
}

ApiResult PostService::listReceived(PgConnection& connection, const Account& caller, int limit, const QString& cursor) {
    return listPosts(connection, caller, false, limit, cursor, cursorCodec_);
}

ApiResult PostService::listSent(PgConnection& connection, const Account& caller, int limit, const QString& cursor) {
    return listPosts(connection, caller, true, limit, cursor, cursorCodec_);
}

ApiResult PostService::getPost(PgConnection& connection, const Account& caller, const QString& postId) {
    if (!isValidUuid(postId)) {
        return postNotFound();
    }

    PgResult result = connection.execParams(
        postSelect(
            QByteArrayLiteral("p.recipient_hidden_at IS NOT NULL, p.retracted_at IS NOT NULL, s.deleted_at IS NOT NULL, r.deleted_at IS NOT NULL, EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id))"),
            QByteArrayLiteral("WHERE p.id = $1::uuid AND ") + kPostIsLive),
        {postId.toUtf8()});
    if (!result.ok()) {
        return internalErrorResult();
    }
    if (result.rows() != 1) {
        return postNotFound();
    }

    const PostRow row = postRow(result, 0);
    const bool isSender = caller.id.compare(row.senderId, Qt::CaseInsensitive) == 0;
    const bool isRecipient = caller.id.compare(row.recipientId, Qt::CaseInsensitive) == 0;
    if (!isSender && !isRecipient) {
        return postNotFound();
    }
    if (isTrue(result.value(0, kPostColumnCount + 1))
        || isTrue(result.value(0, kPostColumnCount + 2))
        || isTrue(result.value(0, kPostColumnCount + 3))
        || isTrue(result.value(0, kPostColumnCount + 4))) {
        return postNotFound();
    }
    if (isRecipient && isTrue(result.value(0, kPostColumnCount))) {
        return postNotFound();
    }
    return jsonResult(200, postJson(row));
}

ApiResult PostService::getPostPreview(PgConnection& connection, const Account& caller, const QString& postId) {
    const MediaResource resource = loadMediaResource(connection, caller, postId);
    if (!resource.accessible || !resource.hasMedia) {
        return postNotFound();
    }
    QByteArray bytes;
    if (!storage_.read(resource.previewStorageKey, &bytes)) {
        return postNotFound();
    }
    ApiResult result = binaryResult(200, QByteArrayLiteral("image/jpeg"), bytes);
    result.headers.append({QByteArrayLiteral("Cache-Control"), QByteArrayLiteral("private, no-store")});
    result.headers.append({QByteArrayLiteral("X-Content-Type-Options"), QByteArrayLiteral("nosniff")});
    return result;
}

ApiResult PostService::getPostMedia(PgConnection& connection, const Account& caller, const QString& postId) {
    const MediaResource resource = loadMediaResource(connection, caller, postId);
    if (!resource.accessible || !resource.hasMedia) {
        return postNotFound();
    }
    QByteArray bytes;
    if (!storage_.read(resource.storageKey, &bytes)) {
        return postNotFound();
    }
    ApiResult result = binaryResult(200, resource.contentType.toLatin1(), bytes);
    result.headers.append({QByteArrayLiteral("Cache-Control"), QByteArrayLiteral("private, no-store")});
    result.headers.append({QByteArrayLiteral("X-Content-Type-Options"), QByteArrayLiteral("nosniff")});
    return result;
}

ApiResult PostService::hidePost(PgConnection& connection, const Account& caller, const QString& postId) {
    if (!isValidUuid(postId)) {
        return postNotFound();
    }
    PgResult updated = connection.execParams(
        QByteArrayLiteral("UPDATE posts p SET recipient_hidden_at = COALESCE(p.recipient_hidden_at, now()) FROM accounts s, accounts r WHERE p.id = $1::uuid AND p.recipient_id = $2::uuid AND s.id = p.sender_id AND r.id = p.recipient_id AND p.retracted_at IS NULL AND s.deleted_at IS NULL AND r.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id)) AND ") + kPostIsLive + QByteArrayLiteral(" RETURNING p.id"),
        {postId.toUtf8(), caller.id.toUtf8()});
    if (!updated.ok()) {
        return internalErrorResult();
    }
    if (updated.rows() != 1) {
        return postNotFound();
    }
    return noContentResult();
}

ApiResult PostService::retractPost(PgConnection& connection, const Account& caller, const QString& postId) {
    if (!isValidUuid(postId)) {
        return postNotFound();
    }
    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }

    PgResult updated = connection.execParams(
        QByteArrayLiteral("UPDATE posts p SET retracted_at = COALESCE(p.retracted_at, now()) FROM accounts s, accounts r WHERE p.id = $1::uuid AND p.sender_id = $2::uuid AND s.id = p.sender_id AND r.id = p.recipient_id AND s.deleted_at IS NULL AND r.deleted_at IS NULL AND NOT EXISTS (SELECT 1 FROM blocks b WHERE (b.blocker_id = p.sender_id AND b.blocked_id = p.recipient_id) OR (b.blocker_id = p.recipient_id AND b.blocked_id = p.sender_id)) AND ") + kPostIsLive + QByteArrayLiteral(" RETURNING p.media_id::text"),
        {postId.toUtf8(), caller.id.toUtf8()});
    if (!updated.ok()) {
        return internalErrorResult();
    }
    if (updated.rows() != 1) {
        transaction.rollback();
        return postNotFound();
    }

    if (!updated.isNull(0, 0)) {
        const QString mediaId = updated.value(0, 0);
        PgResult marked = connection.execParams(
            QByteArrayLiteral("UPDATE media SET purge_requested_at = COALESCE(purge_requested_at, now()) WHERE id = $1::uuid AND purged_at IS NULL RETURNING id"),
            {mediaId.toUtf8()});
        if (!marked.ok()) {
            return internalErrorResult();
        }
        if (marked.rows() == 1) {
            PgResult job = connection.execParams(
                QByteArrayLiteral("INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at) VALUES ($1::uuid, 'retracted', now(), now() + interval '24 hours') ON CONFLICT DO NOTHING"),
                {mediaId.toUtf8()});
            if (!job.ok()) {
                return internalErrorResult();
            }
        }
    }

    if (!transaction.commit()) {
        return internalErrorResult();
    }
    return noContentResult();
}
