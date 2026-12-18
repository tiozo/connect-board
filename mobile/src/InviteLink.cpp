#include "InviteLink.h"

#include "ApiClient.h"
#include "../third_party/qrcodegen/qrcodegen.hpp"

#include <QBuffer>
#include <QImage>
#include <QRegularExpression>

InviteLink InviteLink::read(const QString& text)
{
    static const QRegularExpression pattern(
        QStringLiteral("(https?://[^\\s/?#]+)/join/?#([A-Za-z0-9_-]+)"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(text);
    const QString server = match.hasMatch() ? ApiClient::normalizedUrl(match.captured(1)) : QString();
    return server.isEmpty() ? InviteLink{{}, text.trimmed()} : InviteLink{server, match.captured(2)};
}

QString InviteLink::toString() const
{
    return server + QStringLiteral("/join#") + code;
}

QString InviteLink::qrCode() const
{
    constexpr int kScale = 8;
    // Scanners need this much white around the code.
    constexpr int kBorder = 4;
    const qrcodegen::QrCode code = qrcodegen::QrCode::encodeText(toString().toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
    const int size = code.getSize() + 2 * kBorder;
    QImage image(size, size, QImage::Format_Grayscale8);
    image.fill(Qt::white);
    for (int y = 0; y < code.getSize(); ++y) {
        for (int x = 0; x < code.getSize(); ++x) {
            if (code.getModule(x, y)) {
                image.setPixelColor(x + kBorder, y + kBorder, Qt::black);
            }
        }
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.scaled(size * kScale, size * kScale).save(&buffer, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}
