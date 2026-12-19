#include "api.h"

#include "login_methods.h"
#include "multipart.h"
#include "relationships.h"
#include "welcome_page.h"

#include <QFuture>
#include <QHttpHeaders>
#include <QHttpServerConfiguration>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QStringList>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace {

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

// Empty unless the request carries "Authorization: Bearer <token>".
QByteArray bearerToken(const ApiRequest& request) {
    const int separator = request.authorization.indexOf(' ');
    if (separator <= 0 || request.authorization.left(separator).compare(QByteArrayLiteral("Bearer"), Qt::CaseInsensitive) != 0) {
        return {};
    }
    return request.authorization.mid(separator + 1).trimmed();
}

bool parseBase64Url(const QJsonValue& value, QByteArray* bytes) {
    constexpr int kMaxLength = 2048;
    const QByteArray text = value.toString().toLatin1();
    if (text.isEmpty() || text.size() > kMaxLength) {
        return false;
    }
    const auto decoded = QByteArray::fromBase64Encoding(
        text, QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals | QByteArray::AbortOnBase64DecodingErrors);
    *bytes = *decoded;
    return bool(decoded) && !bytes->isEmpty();
}

// Trims the nickname. Control characters could break up lists where it is shown.
bool parseDisplayName(const QJsonValue& value, QString* name) {
    constexpr int kMaxLength = 40;
    *name = value.toString().trimmed();
    const QList<uint> characters = name->toUcs4();
    if (characters.isEmpty() || characters.size() > kMaxLength) {
        return false;
    }
    return std::none_of(characters.begin(), characters.end(), [](uint character) {
        const QChar::Category category = QChar::category(character);
        return category == QChar::Other_Control || category == QChar::Other_Surrogate
            || category == QChar::Separator_Line || category == QChar::Separator_Paragraph;
    });
}

bool parseLoginRequest(const ApiRequest& request, bool joining, LoginRequest* login, ApiResult* error) {
    QJsonObject object;
    if (!parseJsonObjectBody(request.body, &object)) {
        *error = validationError(QStringLiteral("Request body must be valid JSON."));
        return false;
    }
    QStringList allowed = {
        QStringLiteral("method"), QStringLiteral("challengeId"), QStringLiteral("publicKey"), QStringLiteral("proof")};
    if (joining) {
        allowed += {QStringLiteral("inviteCode"), QStringLiteral("displayName")};
    }
    if (!hasOnlyKeys(object, allowed)) {
        *error = validationError(QStringLiteral("Request body contains unsupported fields."));
        return false;
    }
    login->method = object.value(QStringLiteral("method")).toString();
    login->challengeId = object.value(QStringLiteral("challengeId")).toString();
    if (!loginMethodFor(login->method) || !isValidUuid(login->challengeId)
        || !parseBase64Url(object.value(QStringLiteral("publicKey")), &login->publicKey)
        || !parseBase64Url(object.value(QStringLiteral("proof")), &login->proof)) {
        *error = validationError(QStringLiteral("The sign-in details are invalid."));
        return false;
    }
    if (!joining) {
        return true;
    }
    login->inviteCode = object.value(QStringLiteral("inviteCode")).toString();
    if (!isValidInviteCode(login->inviteCode)) {
        *error = validationError(QStringLiteral("Invite code is invalid."));
        return false;
    }
    if (!parseDisplayName(object.value(QStringLiteral("displayName")), &login->displayName)) {
        *error = validationError(QStringLiteral("Choose a nickname of 1 to 40 characters."));
        return false;
    }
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

Api::Api(QString databaseUrl, const QString& publicUrl, QByteArray cursorSecret, QString mediaRoot, SendLimits limits,
    RequestLimits requestLimits, ClientAddress clientAddress)
    : databaseUrl_(std::move(databaseUrl))
    , cursorSecret_(std::move(cursorSecret))
    , mediaRoot_(std::move(mediaRoot))
    , login_(publicUrl)
    , posts_(cursorSecret_, mediaRoot_, limits)
    , requestLimits_(std::move(requestLimits))
    , clientAddress_(std::move(clientAddress))
    , healthChecks_(defaultHealthChecks(mediaRoot_)) {}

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
    if (!login_.isConfigured()) {
        if (error) {
            *error = QStringLiteral("The public address must be an HTTP or HTTPS URL.");
        }
        return false;
    }
    return true;
}

bool Api::registerRoutes(QHttpServer& server) {
    // Refuses oversized requests before holding them in memory. A picture may be 10 MiB, and the
    // rest of the form needs a little room.
    QHttpServerConfiguration configuration = server.configuration();
    configuration.setMaximumBodySize(11 * 1024 * 1024);
    server.setConfiguration(configuration);

    bool ok = true;

    ok = server.route(
        QStringLiteral("/health"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleHealth(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/join"),
        QHttpServerRequest::Method::Get,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleWelcomePage(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/auth/challenges"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleCreateChallenge(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/auth/join"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleJoin(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/auth/sign-in"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleSignIn(captured); });
        }) != nullptr && ok;

    ok = server.route(
        QStringLiteral("/v1/auth/sign-out"),
        QHttpServerRequest::Method::Post,
        [this](const QHttpServerRequest& request) -> QFuture<QHttpServerResponse> {
            const ApiRequest captured = captureRequest(request);
            return QtConcurrent::run([this, captured]() { return handleSignOut(captured); });
        }) != nullptr && ok;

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

ApiRequest Api::captureRequest(const QHttpServerRequest& request) const {
    ApiRequest captured;
    captured.authorization = request.value(QByteArrayLiteral("Authorization"));
    captured.body = request.body();
    captured.contentType = request.value(QByteArrayLiteral("Content-Type"));
    captured.idempotencyKey = request.value(QByteArrayLiteral("Idempotency-Key"));
    captured.query = request.query();
    captured.info.method = request.method() == QHttpServerRequest::Method::Post ? QByteArrayLiteral("POST") : QByteArray();
    captured.info.path = request.url().path();
    captured.info.address = clientAddress_.resolve(request.remoteAddress(), request.value(QByteArrayLiteral("X-Forwarded-For")));
    return captured;
}

std::optional<ApiResult> Api::overLimit(const RequestInfo& request) const {
    for (const auto& limit : requestLimits_) {
        if (const std::optional<LimitHit> hit = limit->check(request)) {
            ApiResult result = errorResult(429, QStringLiteral("rate_limited"), hit->message);
            result.headers.append({QByteArrayLiteral("Retry-After"), QByteArray::number(hit->retryAfterSeconds)});
            return result;
        }
    }
    return std::nullopt;
}

bool Api::resolveActiveAccount(
    const ApiRequest& request,
    PgConnection& connection,
    Account& account,
    ApiResult& error) const {
    if (const auto limited = overLimit(request.info)) {
        error = *limited;
        return false;
    }
    const QByteArray token = bearerToken(request);
    if (token.isEmpty()) {
        error = unauthorizedResult();
        return false;
    }
    connection = PgConnection::open(databaseUrl_);
    if (!connection.isOpen()) {
        error = internalErrorResult();
        return false;
    }
    const SessionLookup session = login_.findSession(connection, token);
    if (session.status == SessionStatus::Active) {
        account = session.account;
        RequestInfo known = request.info;
        known.accountId = account.id;
        if (const auto limited = overLimit(known)) {
            error = *limited;
            return false;
        }
        return true;
    }
    error = session.status == SessionStatus::Invalid ? unauthorizedResult() : internalErrorResult();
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

// Anyone may ask, so the answer does not say what is wrong.
QHttpServerResponse Api::handleHealth(const ApiRequest& request) {
    if (const auto limited = overLimit(request.info)) {
        return toResponse(*limited);
    }
    const bool healthy = isHealthy(databaseUrl_, healthChecks_);
    ApiResult result = binaryResult(healthy ? 200 : 503, QByteArrayLiteral("text/plain; charset=utf-8"), healthy ? "ok" : "not ok");
    result.headers = {{QByteArrayLiteral("Cache-Control"), QByteArrayLiteral("no-store")}};
    return toResponse(result);
}

QHttpServerResponse Api::handleWelcomePage(const ApiRequest& request) {
    const auto limited = overLimit(request.info);
    return toResponse(limited ? *limited : welcomePage());
}

QHttpServerResponse Api::handleCreateChallenge(const ApiRequest& request) {
    if (const auto limited = overLimit(request.info)) {
        return toResponse(*limited);
    }
    PgConnection connection = PgConnection::open(databaseUrl_);
    return toResponse(connection.isOpen() ? login_.createChallenge(connection) : internalErrorResult());
}

QHttpServerResponse Api::handleJoin(const ApiRequest& request) {
    if (const auto limited = overLimit(request.info)) {
        return toResponse(*limited);
    }
    LoginRequest login;
    ApiResult error;
    if (!parseLoginRequest(request, true, &login, &error)) {
        return toResponse(error);
    }
    PgConnection connection = PgConnection::open(databaseUrl_);
    return toResponse(connection.isOpen() ? login_.join(connection, login) : internalErrorResult());
}

QHttpServerResponse Api::handleSignIn(const ApiRequest& request) {
    if (const auto limited = overLimit(request.info)) {
        return toResponse(*limited);
    }
    LoginRequest login;
    ApiResult error;
    if (!parseLoginRequest(request, false, &login, &error)) {
        return toResponse(error);
    }
    PgConnection connection = PgConnection::open(databaseUrl_);
    return toResponse(connection.isOpen() ? login_.signIn(connection, login) : internalErrorResult());
}

QHttpServerResponse Api::handleSignOut(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(login_.signOut(connection, bearerToken(request)));
}

QHttpServerResponse Api::handleGetMe(const ApiRequest& request) {
    PgConnection connection;
    Account caller;
    ApiResult error;
    if (!resolveActiveAccount(request, connection, caller, error)) {
        return toResponse(error);
    }
    return toResponse(jsonResult(200, {
        {QStringLiteral("id"), caller.id},
        {QStringLiteral("displayName"), caller.displayName},
        {QStringLiteral("createdAt"), caller.createdAt}}));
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
