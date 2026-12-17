#pragma once

#include "api_result.h"
#include "database.h"

#include <QByteArray>
#include <QString>
#include <optional>

struct AuthConfig {
    QString issuer;
    QString audience;
    QByteArray publicKeyPem;
};

struct VerifiedIdentity {
    QString issuer;
    QString subject;
    QString email;
    QString displayName;
};

class TokenVerifier {
public:
    explicit TokenVerifier(AuthConfig config);

    bool canLoadPublicKey(QString* error = nullptr) const;
    std::optional<VerifiedIdentity> verify(const QByteArray& token) const;

private:
    AuthConfig config_;
};

struct Account {
    QString id;
    QString email;
    QString displayName;
    QString createdAt;
};

enum class AccountLookupStatus {
    Found,
    NotMapped,
    Deleted,
    DatabaseError
};

struct AccountLookupResult {
    AccountLookupStatus status = AccountLookupStatus::DatabaseError;
    Account account;
};

AccountLookupResult bootstrapAccount(PgConnection& connection, const VerifiedIdentity& identity);
AccountLookupResult findActiveAccount(PgConnection& connection, const VerifiedIdentity& identity);
ApiResult deleteAccount(PgConnection& connection, const Account& caller);
