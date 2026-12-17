#pragma once

#include <QByteArray>
#include <QString>
#include <optional>

struct CursorPosition {
    QString timestamp;
    QString postId;
};

class CursorCodec {
public:
    explicit CursorCodec(QByteArray secret);

    QString encode(
        const QString& scope,
        const QString& accountId,
        const QString& timestamp,
        const QString& postId) const;

    std::optional<CursorPosition> decode(
        const QString& cursor,
        const QString& scope,
        const QString& accountId) const;

private:
    QByteArray secret_;
};
