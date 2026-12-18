#pragma once

#include "account.h"
#include "api_result.h"
#include "database.h"

#include <QByteArray>
#include <QString>
#include <optional>

// What the app sends to join or sign in. The keys and proof are already decoded.
struct LoginRequest {
    QString method;
    QString challengeId;
    QByteArray publicKey;
    QByteArray proof;
    // Only for joining.
    QString inviteCode;
    QString displayName;
};

enum class SessionStatus {
    Active,
    Invalid,
    DatabaseError
};

struct SessionLookup {
    SessionStatus status = SessionStatus::DatabaseError;
    Account account;
};

class LoginService {
public:
    // The address the app uses for this server; devices sign it.
    explicit LoginService(const QString& publicUrl);

    // Scheme, host and port without a trailing slash; empty when the address is unusable.
    static QString normalizedUrl(const QString& url);
    bool isConfigured() const { return !serverUrl_.isEmpty(); }

    ApiResult createChallenge(PgConnection& connection) const;
    // Creates the account, uses the invitation and adds the friendship, or does none of them.
    ApiResult join(PgConnection& connection, const LoginRequest& request) const;
    ApiResult signIn(PgConnection& connection, const LoginRequest& request) const;
    ApiResult signOut(PgConnection& connection, const QByteArray& token) const;
    SessionLookup findSession(PgConnection& connection, const QByteArray& token) const;

private:
    // The key in its stored form once the proof holds. Uses up the challenge either way.
    std::optional<QByteArray> provenKey(
        PgConnection& connection,
        const LoginRequest& request,
        const QByteArray& action,
        ApiResult* error) const;
    ApiResult startSession(PgConnection& connection, const QString& accountId, int status) const;

    QString serverUrl_;
};
