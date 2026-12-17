#include "multipart.h"

#include <QRegularExpression>
#include <QStringList>

namespace {

QString parameterValue(const QString& headerValue, const QString& parameterName) {
    const QRegularExpression pattern(
        QStringLiteral("(?:^|;)\\s*%1\\s*=\\s*(?:\"([^\"]*)\"|([^;\\s]+))")
            .arg(QRegularExpression::escape(parameterName)),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(headerValue);
    if (!match.hasMatch()) {
        return {};
    }
    return match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);
}

}

MultipartParseResult parseMultipartFormData(const QByteArray& contentType, const QByteArray& body) {
    MultipartParseResult result;

    const QString contentTypeText = QString::fromLatin1(contentType).trimmed();
    if (!contentTypeText.startsWith(QStringLiteral("multipart/form-data"), Qt::CaseInsensitive)) {
        result.error = QStringLiteral("Request must use multipart/form-data.");
        return result;
    }

    const QRegularExpression boundaryPattern(
        QStringLiteral("(?:^|;)\\s*boundary\\s*=\\s*(?:\"([^\"]+)\"|([^;\\s]+))"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch boundaryMatch = boundaryPattern.match(contentTypeText);
    if (!boundaryMatch.hasMatch()) {
        result.error = QStringLiteral("Multipart boundary is missing.");
        return result;
    }
    const QString boundary = boundaryMatch.captured(1).isEmpty() ? boundaryMatch.captured(2) : boundaryMatch.captured(1);
    if (boundary.isEmpty() || boundary.size() > 200 || boundary.contains('\r') || boundary.contains('\n')) {
        result.error = QStringLiteral("Multipart boundary is invalid.");
        return result;
    }

    const QByteArray marker = QByteArrayLiteral("--") + boundary.toUtf8();
    int position = 0;
    if (body.startsWith(marker)) {
        position = marker.size();
    } else {
        const int firstMarker = body.indexOf(marker);
        if (firstMarker < 0) {
            result.error = QStringLiteral("Multipart body is malformed.");
            return result;
        }
        position = firstMarker + marker.size();
    }

    while (true) {
        if (body.mid(position, 2) == QByteArrayLiteral("--")) {
            position += 2;
            break;
        }
        if (body.mid(position, 2) != QByteArrayLiteral("\r\n")) {
            result.error = QStringLiteral("Multipart body is malformed.");
            return result;
        }
        position += 2;

        const int headerEnd = body.indexOf(QByteArrayLiteral("\r\n\r\n"), position);
        if (headerEnd < 0) {
            result.error = QStringLiteral("Multipart part headers are malformed.");
            return result;
        }
        const QByteArray headerBlock = body.mid(position, headerEnd - position);
        position = headerEnd + 4;

        const QByteArray delimiter = QByteArrayLiteral("\r\n") + marker;
        const int nextMarker = body.indexOf(delimiter, position);
        if (nextMarker < 0) {
            result.error = QStringLiteral("Multipart body is incomplete.");
            return result;
        }
        const QByteArray partData = body.mid(position, nextMarker - position);
        position = nextMarker + delimiter.size();

        MultipartPart part;
        const QList<QByteArray> lines = headerBlock.split('\n');
        for (QByteArray line : lines) {
            if (line.endsWith('\r')) {
                line.chop(1);
            }
            const int colon = line.indexOf(':');
            if (colon <= 0) {
                continue;
            }
            const QString headerName = QString::fromLatin1(line.left(colon)).trimmed().toLower();
            const QString headerValue = QString::fromLatin1(line.mid(colon + 1)).trimmed();
            if (headerName == QStringLiteral("content-disposition")) {
                part.name = parameterValue(headerValue, QStringLiteral("name"));
                part.filename = parameterValue(headerValue, QStringLiteral("filename"));
            } else if (headerName == QStringLiteral("content-type")) {
                part.contentType = headerValue.toLatin1();
            }
        }
        if (part.name.isEmpty()) {
            result.error = QStringLiteral("Multipart part is missing a name.");
            return result;
        }
        part.data = partData;
        result.parts.push_back(std::move(part));
    }

    result.ok = true;
    return result;
}
