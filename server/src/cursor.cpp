#include "cursor.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMessageAuthenticationCode>
#include <QRegularExpression>

#include <openssl/crypto.h>

#include <utility>

namespace {

QByteArray base64UrlEncode(const QByteArray& data) {
    return data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

std::optional<QByteArray> base64UrlDecode(const QByteArray& input) {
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
    if (base64UrlEncode(decoded) != input) {
        return std::nullopt;
    }
    return decoded;
}

bool isValidUuid(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    return pattern.match(value).hasMatch();
}

bool isValidTimestamp(const QString& value) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}\\.[0-9]{6}Z$"));
    return pattern.match(value).hasMatch();
}

}

CursorCodec::CursorCodec(QByteArray secret)
    : secret_(std::move(secret)) {}

QString CursorCodec::encode(
    const QString& scope,
    const QString& accountId,
    const QString& timestamp,
    const QString& postId) const {
    QJsonObject payload;
    payload.insert(QStringLiteral("v"), 1);
    payload.insert(QStringLiteral("scope"), scope);
    payload.insert(QStringLiteral("account"), accountId.toLower());
    payload.insert(QStringLiteral("ts"), timestamp);
    payload.insert(QStringLiteral("id"), postId.toLower());

    const QByteArray payloadPart = base64UrlEncode(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    const QByteArray signature = QMessageAuthenticationCode::hash(
        payloadPart,
        secret_,
        QCryptographicHash::Sha256);
    return QString::fromLatin1(payloadPart + '.' + base64UrlEncode(signature));
}

std::optional<CursorPosition> CursorCodec::decode(
    const QString& cursor,
    const QString& scope,
    const QString& accountId) const {
    const QByteArray cursorBytes = cursor.toLatin1();
    const int separator = cursorBytes.lastIndexOf('.');
    if (separator <= 0 || cursorBytes.indexOf('.') != separator) {
        return std::nullopt;
    }

    const QByteArray payloadPart = cursorBytes.left(separator);
    const std::optional<QByteArray> providedSignature = base64UrlDecode(cursorBytes.mid(separator + 1));
    if (!providedSignature) {
        return std::nullopt;
    }
    const QByteArray expectedSignature = QMessageAuthenticationCode::hash(
        payloadPart,
        secret_,
        QCryptographicHash::Sha256);
    if (providedSignature->size() != expectedSignature.size()
        || CRYPTO_memcmp(providedSignature->constData(), expectedSignature.constData(), static_cast<size_t>(expectedSignature.size())) != 0) {
        return std::nullopt;
    }

    const std::optional<QByteArray> payloadBytes = base64UrlDecode(payloadPart);
    if (!payloadBytes) {
        return std::nullopt;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(*payloadBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject payload = document.object();
    const QJsonValue versionValue = payload.value(QStringLiteral("v"));
    if (!versionValue.isDouble() || versionValue.toInt() != 1) {
        return std::nullopt;
    }
    if (payload.value(QStringLiteral("scope")).toString() != scope) {
        return std::nullopt;
    }
    if (payload.value(QStringLiteral("account")).toString().compare(accountId, Qt::CaseInsensitive) != 0) {
        return std::nullopt;
    }
    const QString timestamp = payload.value(QStringLiteral("ts")).toString();
    const QString postId = payload.value(QStringLiteral("id")).toString();
    if (!isValidTimestamp(timestamp) || !isValidUuid(postId)) {
        return std::nullopt;
    }

    CursorPosition position;
    position.timestamp = timestamp;
    position.postId = postId;
    return position;
}
