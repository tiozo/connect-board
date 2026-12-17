#pragma once

#include <QByteArray>
#include <QString>

struct ProcessedMedia {
    QString kind;
    QString contentType;
    int sizeBytes = 0;
    int width = 0;
    int height = 0;
    int frameCount = 0;
    QByteArray fullBytes;
    QByteArray previewBytes;
};

struct MediaProcessResult {
    bool ok = false;
    int errorStatus = 0;
    QString errorCode;
    QString errorMessage;
    ProcessedMedia media;
};

MediaProcessResult processAttachment(const QByteArray& declaredContentType, const QByteArray& bytes);
QString newStorageKey(const QString& suffix);

class MediaStorage {
public:
    explicit MediaStorage(QString root);

    const QString& root() const;
    bool store(
        const QByteArray& fullBytes,
        const QByteArray& previewBytes,
        const QString& fullKey,
        const QString& previewKey,
        QString* error = nullptr);
    bool read(const QString& key, QByteArray* bytes) const;
    bool remove(const QString& key) const;
    QString pathForKey(const QString& key) const;

private:
    QString root_;
};
