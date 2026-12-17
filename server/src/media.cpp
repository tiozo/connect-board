#include "media.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include <utility>

namespace {

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const qint64 written = file.write(bytes);
    if (written != bytes.size() || !file.flush()) {
        file.close();
        QFile::remove(path);
        return false;
    }
    file.close();
    return true;
}

bool validStorageKey(const QString& key) {
    return !key.isEmpty() && !key.contains('/') && !key.contains('\\') && !key.contains(QStringLiteral(".."));
}

}

QString newStorageKey(const QString& suffix) {
    return QUuid::createUuid().toString(QUuid::WithoutBraces) + suffix;
}

MediaStorage::MediaStorage(QString root)
    : root_(std::move(root)) {}

const QString& MediaStorage::root() const {
    return root_;
}

QString MediaStorage::pathForKey(const QString& key) const {
    if (root_.isEmpty() || !validStorageKey(key)) {
        return {};
    }
    return QDir(root_).filePath(key);
}

bool MediaStorage::store(
    const QByteArray& fullBytes,
    const QByteArray& previewBytes,
    const QString& fullKey,
    const QString& previewKey,
    QString* error) {
    if (root_.isEmpty() || !validStorageKey(fullKey) || !validStorageKey(previewKey) || fullKey == previewKey) {
        if (error) {
            *error = QStringLiteral("Invalid media storage configuration.");
        }
        return false;
    }
    if (!QDir().mkpath(root_)) {
        if (error) {
            *error = QStringLiteral("Unable to create media storage directory.");
        }
        return false;
    }

    const QString fullPath = pathForKey(fullKey);
    const QString previewPath = pathForKey(previewKey);
    if (fullPath.isEmpty() || previewPath.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Invalid media storage key.");
        }
        return false;
    }
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString fullTemp = fullPath + QStringLiteral(".tmp-") + token;
    const QString previewTemp = previewPath + QStringLiteral(".tmp-") + token;

    if (!writeFile(fullTemp, fullBytes) || !writeFile(previewTemp, previewBytes)) {
        QFile::remove(fullTemp);
        QFile::remove(previewTemp);
        if (error) {
            *error = QStringLiteral("Unable to write media files.");
        }
        return false;
    }
    if (!QFile::rename(fullTemp, fullPath)) {
        QFile::remove(fullTemp);
        QFile::remove(previewTemp);
        if (error) {
            *error = QStringLiteral("Unable to commit media file.");
        }
        return false;
    }
    if (!QFile::rename(previewTemp, previewPath)) {
        QFile::remove(previewTemp);
        QFile::remove(fullPath);
        if (error) {
            *error = QStringLiteral("Unable to commit preview file.");
        }
        return false;
    }
    return true;
}

bool MediaStorage::read(const QString& key, QByteArray* bytes) const {
    const QString path = pathForKey(key);
    if (path.isEmpty()) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    *bytes = file.readAll();
    return true;
}

bool MediaStorage::remove(const QString& key) const {
    const QString path = pathForKey(key);
    if (path.isEmpty()) {
        return false;
    }
    if (!QFileInfo::exists(path)) {
        return true;
    }
    return QFile::remove(path);
}
