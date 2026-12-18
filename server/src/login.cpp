#include "login.h"

#include "login_methods.h"
#include "relationships.h"

#include <QCryptographicHash>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QUrl>

#include <array>

namespace {

constexpr int kSecretBytes = 32;

QByteArray randomBytes() {
    std::array<quint32, kSecretBytes / sizeof(quint32)> words;
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    return QByteArray(reinterpret_cast<const char*>(words.data()), kSecretBytes);
}

QByteArray base64Url(const QByteArray& bytes) {
    return bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

QByteArray bytea(const QByteArray& bytes) {
    return QByteArrayLiteral("\\x") + bytes.toHex();
}

QByteArray tokenHash(const QByteArray& token) {
    return bytea(QCryptographicHash::hash(token, QCryptographicHash::Sha256));
}

ApiResult loginFailed() {
    return errorResult(401, QStringLiteral("login_failed"), QStringLiteral("This device could not prove its identity. Try again."));
}

// Empty when the key has no account. Sets ok to false on a database error.
QString accountForKey(PgConnection& connection, const QString& method, const QByteArray& key, bool* ok) {
    PgResult found = connection.execParams(
        QByteArrayLiteral("SELECT c.account_id::text FROM credentials c JOIN accounts a ON a.id = c.account_id "
                          "WHERE c.public_key = $1::bytea AND c.method = $2 AND a.deleted_at IS NULL"),
        {bytea(key), method.toUtf8()});
    *ok = found.ok();
    return found.ok() && found.rows() == 1 ? found.value(0, 0) : QString();
}

}

LoginService::LoginService(const QString& publicUrl)
    : serverUrl_(normalizedUrl(publicUrl)) {}

// The app does the same in ApiClient::normalizedUrl. They must agree.
QString LoginService::normalizedUrl(const QString& url) {
    const QUrl parsed(url.trimmed(), QUrl::StrictMode);
    const QString scheme = parsed.scheme();
    if (!parsed.isValid() || parsed.host().isEmpty() || (scheme != QStringLiteral("http") && scheme != QStringLiteral("https"))) {
        return {};
    }
    const int port = parsed.port();
    const bool standardPort = port == -1 || port == (scheme == QStringLiteral("https") ? 443 : 80);
    QUrl origin;
    origin.setScheme(scheme);
    origin.setHost(parsed.host());
    origin.setPort(standardPort ? -1 : port);
    return origin.toString(QUrl::FullyEncoded);
}

ApiResult LoginService::createChallenge(PgConnection& connection) const {
    const QByteArray nonce = randomBytes();
    PgResult created = connection.execParams(
        QByteArrayLiteral("INSERT INTO login_challenges (nonce) VALUES ($1::bytea) "
                          "RETURNING id::text, to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')"),
        {bytea(nonce)});
    if (!created.ok() || created.rows() != 1) {
        return internalErrorResult();
    }
    return jsonResult(201, {
        {QStringLiteral("id"), created.value(0, 0)},
        {QStringLiteral("nonce"), QString::fromLatin1(base64Url(nonce))},
        {QStringLiteral("expiresAt"), created.value(0, 1)}});
}

std::optional<QByteArray> LoginService::provenKey(
    PgConnection& connection,
    const LoginRequest& request,
    const QByteArray& action,
    ApiResult* error) const {
    // Deleting it first means a challenge works once, even when the proof is wrong.
    PgResult challenge = connection.execParams(
        QByteArrayLiteral("DELETE FROM login_challenges WHERE id = $1::uuid RETURNING encode(nonce, 'hex'), expires_at > now()"),
        {request.challengeId.toUtf8()});
    if (!challenge.ok()) {
        *error = internalErrorResult();
        return std::nullopt;
    }
    *error = loginFailed();
    if (challenge.rows() != 1 || challenge.value(0, 1) != QStringLiteral("t")) {
        return std::nullopt;
    }
    const LoginMethod* method = loginMethodFor(request.method);
    if (!method) {
        return std::nullopt;
    }
    const QByteArray key = method->normalizedKey(request.publicKey);
    const LoginChallenge expected{action, serverUrl_, QByteArray::fromHex(challenge.value(0, 0).toLatin1())};
    if (key.isEmpty() || !method->verify(key, expected, request.proof)) {
        return std::nullopt;
    }
    return key;
}

ApiResult LoginService::join(PgConnection& connection, const LoginRequest& request) const {
    ApiResult error;
    const std::optional<QByteArray> key = provenKey(connection, request, QByteArrayLiteral("join"), &error);
    if (!key) {
        return error;
    }

    // The first answer may have been lost on the way, so joining again just signs in.
    bool ok = false;
    const QString existing = accountForKey(connection, request.method, *key, &ok);
    if (!ok) {
        return internalErrorResult();
    }
    if (!existing.isEmpty()) {
        return startSession(connection, existing, 200);
    }

    PgTransaction transaction(connection);
    if (!transaction.ok()) {
        return internalErrorResult();
    }
    PgResult created = connection.execParams(
        QByteArrayLiteral("INSERT INTO accounts (display_name) VALUES ($1) RETURNING id::text"),
        {request.displayName.toUtf8()});
    if (!created.ok() || created.rows() != 1) {
        return internalErrorResult();
    }
    Account account;
    account.id = created.value(0, 0);
    PgResult credential = connection.execParams(
        QByteArrayLiteral("INSERT INTO credentials (account_id, method, public_key) VALUES ($1::uuid, $2, $3::bytea)"),
        {account.id.toUtf8(), request.method.toUtf8(), bytea(*key)});
    if (!credential.ok()) {
        // The same device joined twice at once. It signs in on its next try.
        return credential.sqlState() == QStringLiteral("23505") ? loginFailed() : internalErrorResult();
    }
    const ApiResult redeemed = redeemInvitationToJoin(connection, account, request.inviteCode);
    if (redeemed.status != 201) {
        return redeemed;
    }
    const ApiResult session = startSession(connection, account.id, 201);
    if (session.status != 201) {
        return session;
    }
    return transaction.commit() ? session : internalErrorResult();
}

ApiResult LoginService::signIn(PgConnection& connection, const LoginRequest& request) const {
    ApiResult error;
    const std::optional<QByteArray> key = provenKey(connection, request, QByteArrayLiteral("sign-in"), &error);
    if (!key) {
        return error;
    }
    bool ok = false;
    const QString accountId = accountForKey(connection, request.method, *key, &ok);
    if (!ok) {
        return internalErrorResult();
    }
    if (accountId.isEmpty()) {
        return errorResult(401, QStringLiteral("not_joined"), QStringLiteral("This device has no account here. Join with an invite code."));
    }
    return startSession(connection, accountId, 200);
}

ApiResult LoginService::startSession(PgConnection& connection, const QString& accountId, int status) const {
    const QByteArray token = base64Url(randomBytes());
    PgResult session = connection.execParams(
        QByteArrayLiteral("WITH used AS (UPDATE accounts SET last_used_at = now() WHERE id = $1::uuid AND deleted_at IS NULL "
                          "RETURNING id, display_name, created_at), "
                          "started AS (INSERT INTO sessions (token_hash, account_id) SELECT $2::bytea, id FROM used RETURNING expires_at) "
                          "SELECT used.id::text, used.display_name, "
                          "to_char(used.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), "
                          "to_char(started.expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') FROM used, started"),
        {accountId.toUtf8(), tokenHash(token)});
    if (!session.ok()) {
        return internalErrorResult();
    }
    if (session.rows() != 1) {
        return loginFailed();
    }
    ApiResult result = jsonResult(status, {
        {QStringLiteral("token"), QString::fromLatin1(token)},
        {QStringLiteral("expiresAt"), session.value(0, 3)},
        {QStringLiteral("account"), QJsonObject{
            {QStringLiteral("id"), session.value(0, 0)},
            {QStringLiteral("displayName"), session.value(0, 1)},
            {QStringLiteral("createdAt"), session.value(0, 2)}}}});
    result.headers.append({QByteArrayLiteral("Cache-Control"), QByteArrayLiteral("no-store")});
    return result;
}

ApiResult LoginService::signOut(PgConnection& connection, const QByteArray& token) const {
    PgResult ended = connection.execParams(
        QByteArrayLiteral("DELETE FROM sessions WHERE token_hash = $1::bytea"), {tokenHash(token)});
    return ended.ok() ? noContentResult() : internalErrorResult();
}

SessionLookup LoginService::findSession(PgConnection& connection, const QByteArray& token) const {
    PgResult found = connection.execParams(
        QByteArrayLiteral("SELECT a.id::text, a.display_name, to_char(a.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
                          "FROM sessions s JOIN accounts a ON a.id = s.account_id "
                          "WHERE s.token_hash = $1::bytea AND s.expires_at > now() AND a.deleted_at IS NULL"),
        {tokenHash(token)});
    if (!found.ok()) {
        return {SessionStatus::DatabaseError, {}};
    }
    if (found.rows() != 1) {
        return {SessionStatus::Invalid, {}};
    }
    return {SessionStatus::Active, {found.value(0, 0), found.value(0, 1), found.value(0, 2)}};
}
