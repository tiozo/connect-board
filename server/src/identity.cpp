#include "identity.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QVector>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

#include <memory>
#include <utility>

namespace {

using EvpPkeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using EvpMdCtxPtr = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
using BioPtr = std::unique_ptr<BIO, decltype(&BIO_free)>;

std::optional<QByteArray> decodeBase64Url(const QByteArray& input) {
    if (input.isEmpty() || input.size() % 4 == 1) {
        return std::nullopt;
    }
    for (const char character : input) {
        const bool valid = (character >= 'A' && character <= 'Z')
            || (character >= 'a' && character <= 'z')
            || (character >= '0' && character <= '9')
            || character == '-'
            || character == '_';
        if (!valid) {
            return std::nullopt;
        }
    }

    QByteArray padded = input;
    const int padding = (4 - padded.size() % 4) % 4;
    if (padding > 0) {
        padded.append(QByteArray(padding, '='));
    }
    const QByteArray decoded = QByteArray::fromBase64(padded, QByteArray::Base64UrlEncoding);
    const QByteArray reencoded = decoded.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    if (reencoded != input) {
        return std::nullopt;
    }
    return decoded;
}

bool parseJsonObject(const QByteArray& bytes, QJsonObject* object) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return false;
    }
    *object = document.object();
    return true;
}

bool audienceMatches(const QJsonValue& audienceClaim, const QString& expected) {
    if (audienceClaim.isString()) {
        return audienceClaim.toString() == expected;
    }
    if (!audienceClaim.isArray()) {
        return false;
    }
    const QJsonArray audiences = audienceClaim.toArray();
    for (const QJsonValue& value : audiences) {
        if (value.isString() && value.toString() == expected) {
            return true;
        }
    }
    return false;
}

EvpPkeyPtr loadPublicKey(const QByteArray& pem) {
    BioPtr bio(BIO_new_mem_buf(pem.constData(), pem.size()), &BIO_free);
    if (!bio) {
        return EvpPkeyPtr(nullptr, &EVP_PKEY_free);
    }
    return EvpPkeyPtr(PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr), &EVP_PKEY_free);
}

}

TokenVerifier::TokenVerifier(AuthConfig config)
    : config_(std::move(config)) {}

bool TokenVerifier::canLoadPublicKey(QString* error) const {
    if (config_.publicKeyPem.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Public key is empty.");
        }
        return false;
    }
    const EvpPkeyPtr key = loadPublicKey(config_.publicKeyPem);
    if (!key) {
        if (error) {
            *error = QStringLiteral("Public key could not be parsed.");
        }
        return false;
    }
    if (!config_.issuer.isEmpty() && !config_.audience.isEmpty()) {
        return true;
    }
    if (error) {
        *error = QStringLiteral("Issuer and audience must be configured.");
    }
    return false;
}

std::optional<VerifiedIdentity> TokenVerifier::verify(const QByteArray& token) const {
    const QList<QByteArray> parts = token.split('.');
    if (parts.size() != 3) {
        return std::nullopt;
    }

    const std::optional<QByteArray> headerBytes = decodeBase64Url(parts.at(0));
    const std::optional<QByteArray> payloadBytes = decodeBase64Url(parts.at(1));
    const std::optional<QByteArray> signature = decodeBase64Url(parts.at(2));
    if (!headerBytes || !payloadBytes || !signature) {
        return std::nullopt;
    }

    QJsonObject header;
    if (!parseJsonObject(*headerBytes, &header)) {
        return std::nullopt;
    }
    if (header.value(QStringLiteral("alg")).toString() != QStringLiteral("RS256")) {
        return std::nullopt;
    }

    const EvpPkeyPtr key = loadPublicKey(config_.publicKeyPem);
    if (!key) {
        return std::nullopt;
    }

    const QByteArray signingInput = parts.at(0) + '.' + parts.at(1);
    const EvpMdCtxPtr context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context) {
        return std::nullopt;
    }
    if (EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1) {
        return std::nullopt;
    }
    if (EVP_DigestVerifyUpdate(context.get(), signingInput.constData(), signingInput.size()) != 1) {
        return std::nullopt;
    }
    if (EVP_DigestVerifyFinal(
            context.get(),
            reinterpret_cast<const unsigned char*>(signature->constData()),
            static_cast<size_t>(signature->size())) != 1) {
        return std::nullopt;
    }

    QJsonObject payload;
    if (!parseJsonObject(*payloadBytes, &payload)) {
        return std::nullopt;
    }

    const QJsonValue issuerClaim = payload.value(QStringLiteral("iss"));
    if (!issuerClaim.isString() || issuerClaim.toString() != config_.issuer) {
        return std::nullopt;
    }
    if (!audienceMatches(payload.value(QStringLiteral("aud")), config_.audience)) {
        return std::nullopt;
    }

    const QJsonValue expiryClaim = payload.value(QStringLiteral("exp"));
    if (!expiryClaim.isDouble()) {
        return std::nullopt;
    }
    const double expiry = expiryClaim.toDouble();
    if (!(expiry > static_cast<double>(QDateTime::currentSecsSinceEpoch()))) {
        return std::nullopt;
    }

    const QJsonValue emailVerifiedClaim = payload.value(QStringLiteral("email_verified"));
    if (!emailVerifiedClaim.isBool() || !emailVerifiedClaim.toBool()) {
        return std::nullopt;
    }

    const QJsonValue emailClaim = payload.value(QStringLiteral("email"));
    const QJsonValue subjectClaim = payload.value(QStringLiteral("sub"));
    if (!emailClaim.isString() || !subjectClaim.isString()) {
        return std::nullopt;
    }
    const QString email = emailClaim.toString().trimmed();
    const QString subject = subjectClaim.toString();
    if (email.isEmpty() || subject.trimmed().isEmpty()) {
        return std::nullopt;
    }

    QString displayName = payload.value(QStringLiteral("name")).toString().trimmed();
    if (displayName.isEmpty()) {
        displayName = email;
    }
    if (displayName.size() > 100) {
        displayName = displayName.left(100);
    }

    VerifiedIdentity identity;
    identity.issuer = config_.issuer;
    identity.subject = subject;
    identity.email = email;
    identity.displayName = displayName;
    return identity;
}

AccountLookupResult bootstrapAccount(PgConnection& connection, const VerifiedIdentity& identity) {
    PgResult insert = connection.execParams(
        QByteArrayLiteral("INSERT INTO accounts (issuer, subject, email, display_name) VALUES ($1, $2, $3, $4) ON CONFLICT (issuer, subject) DO NOTHING"),
        {identity.issuer.toUtf8(), identity.subject.toUtf8(), identity.email.toUtf8(), identity.displayName.toUtf8()});
    if (!insert.ok()) {
        return {AccountLookupStatus::DatabaseError, {}};
    }

    PgResult select = connection.execParams(
        QByteArrayLiteral("SELECT id::text, email, display_name, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), deleted_at IS NOT NULL FROM accounts WHERE issuer = $1 AND subject = $2"),
        {identity.issuer.toUtf8(), identity.subject.toUtf8()});
    if (!select.ok()) {
        return {AccountLookupStatus::DatabaseError, {}};
    }
    if (select.rows() != 1) {
        return {AccountLookupStatus::DatabaseError, {}};
    }
    if (select.value(0, 4) == QStringLiteral("t")) {
        return {AccountLookupStatus::Deleted, {}};
    }

    Account account;
    account.id = select.value(0, 0);
    account.email = select.value(0, 1);
    account.displayName = select.value(0, 2);
    account.createdAt = select.value(0, 3);
    return {AccountLookupStatus::Found, account};
}

AccountLookupResult findActiveAccount(PgConnection& connection, const VerifiedIdentity& identity) {
    PgResult select = connection.execParams(
        QByteArrayLiteral("SELECT id::text, email, display_name, to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"'), deleted_at IS NOT NULL FROM accounts WHERE issuer = $1 AND subject = $2"),
        {identity.issuer.toUtf8(), identity.subject.toUtf8()});
    if (!select.ok()) {
        return {AccountLookupStatus::DatabaseError, {}};
    }
    if (select.rows() == 0) {
        return {AccountLookupStatus::NotMapped, {}};
    }
    if (select.rows() != 1) {
        return {AccountLookupStatus::DatabaseError, {}};
    }
    if (select.value(0, 4) == QStringLiteral("t")) {
        return {AccountLookupStatus::Deleted, {}};
    }

    Account account;
    account.id = select.value(0, 0);
    account.email = select.value(0, 1);
    account.displayName = select.value(0, 2);
    account.createdAt = select.value(0, 3);
    return {AccountLookupStatus::Found, account};
}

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

    PgResult updated = connection.execParams(
        QByteArrayLiteral("UPDATE accounts SET deleted_at = now() WHERE id = $1::uuid"),
        {caller.id.toUtf8()});
    if (!updated.ok()) {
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
