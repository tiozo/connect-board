#include "api.h"

#include "multipart.h"
#include "relationships.h"

#include <QFuture>
#include <QHttpHeaders>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QStringList>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

namespace {

ApiRequest captureRequest(const QHttpServerRequest& request) {
    ApiRequest captured;
    captured.authorization = request.value(QByteArrayLiteral("Authorization"));
    captured.body = request.body();
    captured.contentType = request.value(QByteArrayLiteral("Content-Type"));
    captured.idempotencyKey = request.value(QByteArrayLiteral("Idempotency-Key"));
    captured.query = request.query();
    return captured;
}

bool decodeUtf8(const QByteArray& bytes, QString* text) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder.decode(bytes);
    if (decoder.hasError()) {
        return false;
    }
    *text = decoded;
    return true;
}

bool isValidUuid(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    return pattern.match(value).hasMatch();
}

bool isValidInviteCode(const QString& value) {
    if (value.isEmpty() || value.size() > 256) {
        return false;
    }
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9_-]+$"));
    return pattern.match(value).hasMatch();
}

bool parseJsonObjectBody(const QByteArray& body, QJsonObject* object) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return false;
    }
    *object = document.object();
    return true;
}

bool hasOnlyKeys(const QJsonObject& object, const QStringList& allowed) {
    const QStringList keys = object.keys();
    for (const QString& key : keys) {
        if (!allowed.contains(key)) {
            return false;
        }
    }
    return true;
}

bool parseInviteCodeRequest(const ApiRequest& request, QString* code, ApiResult* error) {
    QJsonObject object;
    if (!parseJsonObjectBody(request.body, &object)) {
        *error = validationError(QStringLiteral("Request body must be valid JSON."));
        return false;
    }
    if (!hasOnlyKeys(object, {QStringLiteral("code")})) {
        *error = validationError(QStringLiteral("Request body contains unsupported fields."));
        return false;
    }
    const QJsonValue codeValue = object.value(QStringLiteral("code"));
    if (!codeValue.isString() || !isValidInviteCode(codeValue.toString())) {
        *error = validationError(QStringLiteral("Invite code is invalid."));
        return false;
    }
    *code = codeValue.toString();
    return true;
}

bool parseBlockRequest(const ApiRequest& request, QString* accountId, ApiResult* error) {
    QJsonObject object;
    if (!parseJsonObjectBody(request.body, &object)) {
        *error = validationError(QStringLiteral("Request body must be valid JSON."));
        return false;
    }
    if (!hasOnlyKeys(object, {QStringLiteral("accountId")})) {
        *error = validationError(QStringLiteral("Request body contains unsupported fields."));
        return false;
    }
    const QJsonValue accountValue = object.value(QStringLiteral("accountId"));
    if (!accountValue.isString() || !isValidUuid(accountValue.toString())) {
        *error = validationError(QStringLiteral("Account identifier is invalid."));
        return false;
    }
    *accountId = accountValue.toString();
    return true;
}

bool parseSendPostRequest(const ApiRequest& request, SendPostInput* input, ApiResult* error) {
    const MultipartParseResult multipart = parseMultipartFormData(request.contentType, request.body);
    if (!multipart.ok) {
        *error = validationError(multipart.error.isEmpty() ? QStringLiteral("Request body is invalid.") : multipart.error);
        return false;
    }

    input->idempotencyKey = QString::fromLatin1(request.idempotencyKey).trimmed();
    bool hasRecipient = false;
    bool hasNote = false;
    bool hasAttachment = false;

    for (const MultipartPart& part : multipart.parts) {
        if (part.name == QStringLiteral("recipientId")) {
            if (hasRecipient || !part.filename.isEmpty() || !decodeUtf8(part.data, &input->recipientId)) {
                *error = validationError(QStringLiteral("Recipient identifier is invalid."));
                return false;
            }
            hasRecipient = true;
        } else if (part.name == QStringLiteral("note")) {
            QString note;
            if (hasNote || !part.filename.isEmpty() || !decodeUtf8(part.data, &note)) {
                *error = validationError(QStringLiteral("Note is invalid."));
                return false;
            }
            input->note = note;
            hasNote = true;
        } else if (part.name == QStringLiteral("attachment")) {
            if (hasAttachment) {
                *error = validationError(QStringLiteral("Only one attachment is allowed."));
                return false;
            }
            input->hasAttachment = true;
            input->attachmentBytes = part.data;
            input->attachmentContentType = part.contentType;
            input->attachmentFilename = part.filename;
            hasAttachment = true;
        } else {
            *error = validationError(QStringLiteral("Request body contains unsupported fields."));
            return false;
        }
    }

    if (!hasRecipient) {
        *error = validationError(QStringLiteral("recipientId is required."));
        return false;
    }
    return true;
}

bool parsePagination(const ApiRequest& request, int* limit, QString* cursor, ApiResult* error) {
    *limit = 24;
    *cursor = QString();
    if (request.query.hasQueryItem(QStringLiteral("limit"))) {
        const QString rawLimit = request.query.queryItemValue(QStringLiteral("limit"));
        bool ok = false;
        const int parsed = rawLimit.toInt(&ok);
        if (!ok || parsed < 1 || parsed > 50) {
            *error = validationError(QStringLiteral("Limit must be between 1 and 50."));
            return false;
        }
        *limit = parsed;
    }
    if (request.query.hasQueryItem(QStringLiteral("cursor"))) {
        const QString rawCursor = request.query.queryItemValue(QStringLiteral("cursor"));
        if (rawCursor.isEmpty() || rawCursor.size() > 2048) {
            *error = errorResult(400, QStringLiteral("invalid_cursor"), QStringLiteral("The pagination cursor is invalid for this list."));
            return false;
        }
        *cursor = rawCursor;
    }
    return true;
}

}

Api::Api(QString databaseUrl, AuthConfig authConfig, QByteArray cursorSecret, QString mediaRoot, SendLimits limits)
    : databaseUrl_(std::move(databaseUrl))
    , cursorSecret_(std::move(cursorSecret))
    , mediaRoot_(std::move(mediaRoot))
    , verifier_(std::move(authConfig))
    , posts_(cursorSecret_, mediaRoot_, limits) {}

bool Api::validate(QString* error) const {
    if (cursorSecret_.size() < 16) {
        if (error) {
            *error = QStringLiteral("Cursor secret must be at least 16 bytes.");
        }
        return false;
    }
    if (mediaRoot_.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Media storage root must be configured.");
        }
        return false;
    }
    return verifier_.canLoadPublicKey(error);
}

bool Api::registerRoutes(QHttpServer& server) {
    bool ok = true;

    ok = server.route(
        QStringLiteral("/v1/me"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleGetMe(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/me"),
        QHttpServerRequest::Method::Delete,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleDeleteAccount(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/invitations"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleCreateInvitation(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/invitations"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleListInvitations(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/invitations/preview"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handlePreviewInvitation(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/invitations/accept"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleAcceptInvitation(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/invitations/<arg>"),
        QHttpServerRequest::Method::Delete,
        [this](const QString& invitationId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, invitationId, captured]() {
                return handleCancelInvitation(invitationId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/friends"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleListFriends(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/friendships/<arg>"),
        QHttpServerRequest::Method::Delete,
        [this](const QString& accountId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, accountId, captured]() {
                return handleRemoveFriend(accountId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/blocks"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleListBlocks(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/blocks"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleBlockAccount(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/blocks/<arg>"),
        QHttpServerRequest::Method::Delete,
        [this](const QString& accountId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, accountId, captured]() {
                return handleUnblockAccount(accountId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleSendPost(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/received"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleListReceivedPosts(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/sent"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleListSentPosts(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/<arg>/hide"),
        QHttpServerRequest::Method::Post,
        [this](const QString& postId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, postId, captured]() {
                return handleHidePost(postId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/<arg>/retract"),
        QHttpServerRequest::Method::Post,
        [this](const QString& postId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, postId, captured]() {
                return handleRetractPost(postId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/<arg>/preview"),
        QHttpServerRequest::Method::Get,
        [this](const QString& postId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, postId, captured]() {
                return handleGetPostPreview(postId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/<arg>/media"),
        QHttpServerRequest::Method::Get,
        [this](const QString& postId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, postId, captured]() {
                return handleGetPostMedia(postId, captured);
            });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/posts/<arg>"),
        QHttpServerRequest::Method::Get,
        [this](const QString& postId, const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, postId, captured]() {
                return handleGetPost(postId, captured);
            });
        }) != nullptr && ok;

    return ok;
}

std::optional<VerifiedIdentity> Api::authenticate(const ApiRequest& request) const {
    if (request.authorization.isEmpty()) {
        return std::nullopt;
    }
    const int separator = request.authorization.indexOf(' ');
    if (separator <= 0) {
        return std::nullopt;
    }
    const QByteArray scheme = request.authorization.left(separator);
    if (scheme.compare(QByteArrayLiteral("Bearer"), Qt::CaseInsensitive) != 0) {
        return std::nullopt;
    }
    const QByteArray token = request.authorization.mid(separator + 1).trimmed();
    if (token.isEmpty()) {
        return std::nullopt;
    }
    return verifier_.verify(token);
}

bool Api::resolveActiveAccount(
    const ApiRequest& request,
    PgConnection& connection,
    Account& account,
    ApiResult& error) const {
    const std::optional<VerifiedIdentity> identity = authenticate(request);
    if (!identity) {
        error = unauthorizedResult();
        return false;
    }
    QString dbError;
    connection = PgConnection::open(databaseUrl_, &dbError);
    if (!connection.isOpen()) {
        error = internalErrorResult();
        return false;
    }
    const AccountLookupResult lookup = findActiveAccount(connection, *identity);
    if (lookup.status == AccountLookupStatus::Found) {
        account = lookup.account;
        return true;
    }
    if (lookup.status == AccountLookupStatus::NotMapped || lookup.status == AccountLookupStatus::Deleted) {
        error = unauthorizedResult();
        return false;
    }
    error = internalErrorResult();
    return false;
}

QHttpServerResponse Api::toResponse(const ApiResult& result) {
    const auto status = static_cast<QHttpServerResponse::StatusCode>(result.status);
    QHttpServerResponse response = result.binary
        ? QHttpServerResponse(result.binaryContentType, result.binaryBody, status)
        : (result.hasBody
            ? QHttpServerResponse(
                  QByteArrayLiteral("application/json"),
                  QJsonDocument(result.body).toJson(QJsonDocument::Compact),
                  status)
            : QHttpServerResponse(QByteArray(), status));
    if (!result.headers.isEmpty()) {
        QHttpHeaders headers = response.headers();
        for (const auto& header : result.headers) {
            headers.append(QString::fromLatin1(header.first), QString::fromLatin1(header.second));
        }
        response.setHeaders(std::move(headers));
    }
    return response;
}

QHttpServerResponse Api::handleGetMe(const ApiRequest& request) {
    const std::optional<VerifiedIdentity> identity = authenticate(request);
    if (!identity) {
        return toResponse(unauthorizedResult());
    }

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    if (!connection.isOpen()) {
        return toResponse(internalErrorResult());
    }

    const AccountLookupResult lookup = bootstrapAccount(connection, *identity);
    if (lookup.status == AccountLookupStatus::NotMapped || lookup.status == AccountLookupStatus::Deleted) {
        return toResponse(unauthorizedResult());
    }
    if (lookup.status != AccountLookupStatus::Found) {
        return toResponse(internalErrorResult());
    }

    QJsonObject body;
    body.insert(QStringLiteral("id"), lookup.account.id);
    body.insert(QStringLiteral("email"), lookup.account.email);
    body.insert(QStringLiteral("displayName"), lookup.account.displayName);
    body.insert(QStringLiteral("createdAt"), lookup.account.createdAt);
    return toResponse(jsonResult(200, body));
}

QHttpServerResponse Api::handleCreateInvitation(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(createInvitation(connection, caller));
}

QHttpServerResponse Api::handleListInvitations(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(listInvitations(connection, caller));
}

QHttpServerResponse Api::handlePreviewInvitation(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    QString code;
    if (!parseInviteCodeRequest(request, &code, &error)) {
        return toResponse(error);
    }
    return toResponse(previewInvitation(connection, caller, code));
}

QHttpServerResponse Api::handleAcceptInvitation(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    QString code;
    if (!parseInviteCodeRequest(request, &code, &error)) {
        return toResponse(error);
    }
    return toResponse(acceptInvitation(connection, caller, code));
}

QHttpServerResponse Api::handleCancelInvitation(const QString& invitationId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    if (!isValidUuid(invitationId)) {
        return toResponse(errorResult(404, QStringLiteral("invitation_not_found"), QStringLiteral("Invitation not found.")));
    }
    return toResponse(cancelInvitation(connection, caller, invitationId));
}

QHttpServerResponse Api::handleListFriends(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(listFriends(connection, caller));
}

QHttpServerResponse Api::handleRemoveFriend(const QString& accountId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    if (!isValidUuid(accountId)) {
        return toResponse(noContentResult());
    }
    return toResponse(removeFriend(connection, caller, accountId));
}

QHttpServerResponse Api::handleListBlocks(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(listBlocks(connection, caller));
}

QHttpServerResponse Api::handleBlockAccount(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    QString accountId;
    if (!parseBlockRequest(request, &accountId, &error)) {
        return toResponse(error);
    }
    return toResponse(blockAccount(connection, caller, accountId));
}

QHttpServerResponse Api::handleUnblockAccount(const QString& accountId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    if (!isValidUuid(accountId)) {
        return toResponse(noContentResult());
    }
    return toResponse(unblockAccount(connection, caller, accountId));
}

QHttpServerResponse Api::handleSendPost(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    SendPostInput input;
    if (!parseSendPostRequest(request, &input, &error)) {
        return toResponse(error);
    }
    return toResponse(posts_.createPost(connection, caller, input));
}

QHttpServerResponse Api::handleListReceivedPosts(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    int limit = 24;
    QString cursor;
    if (!parsePagination(request, &limit, &cursor, &error)) {
        return toResponse(error);
    }
    return toResponse(posts_.listReceived(connection, caller, limit, cursor));
}

QHttpServerResponse Api::handleListSentPosts(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    int limit = 24;
    QString cursor;
    if (!parsePagination(request, &limit, &cursor, &error)) {
        return toResponse(error);
    }
    return toResponse(posts_.listSent(connection, caller, limit, cursor));
}

QHttpServerResponse Api::handleGetPost(const QString& postId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(posts_.getPost(connection, caller, postId));
}

QHttpServerResponse Api::handleGetPostPreview(const QString& postId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(posts_.getPostPreview(connection, caller, postId));
}

QHttpServerResponse Api::handleGetPostMedia(const QString& postId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(posts_.getPostMedia(connection, caller, postId));
}

QHttpServerResponse Api::handleHidePost(const QString& postId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(posts_.hidePost(connection, caller, postId));
}

QHttpServerResponse Api::handleRetractPost(const QString& postId, const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(posts_.retractPost(connection, caller, postId));
}

QHttpServerResponse Api::handleDeleteAccount(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(deleteAccount(connection, caller));
}
