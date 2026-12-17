#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>

struct ApiResult {
    int status = 500;
    QJsonObject body;
    bool hasBody = true;
    QList<QPair<QByteArray, QByteArray>> headers;
    bool binary = false;
    QByteArray binaryContentType;
    QByteArray binaryBody;
};

inline ApiResult jsonResult(int status, const QJsonObject& body) {
    ApiResult result;
    result.status = status;
    result.body = body;
    result.hasBody = true;
    return result;
}

inline ApiResult binaryResult(int status, const QByteArray& contentType, const QByteArray& body) {
    ApiResult result;
    result.status = status;
    result.hasBody = false;
    result.binary = true;
    result.binaryContentType = contentType;
    result.binaryBody = body;
    return result;
}

inline ApiResult errorResult(int status, const QString& code, const QString& message) {
    ApiResult result;
    result.status = status;
    result.body.insert(QStringLiteral("code"), code);
    result.body.insert(QStringLiteral("message"), message);
    result.hasBody = true;
    return result;
}

inline ApiResult noContentResult() {
    ApiResult result;
    result.status = 204;
    result.hasBody = false;
    return result;
}

inline ApiResult internalErrorResult() {
    return errorResult(500, QStringLiteral("internal_error"), QStringLiteral("Internal server error."));
}

inline ApiResult unauthorizedResult() {
    return errorResult(401, QStringLiteral("unauthorized"), QStringLiteral("Valid authentication is required."));
}

inline ApiResult validationError(const QString& message) {
    return errorResult(400, QStringLiteral("validation_failed"), message);
}
