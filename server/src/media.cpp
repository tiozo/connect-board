#include "media.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QUuid>

#include <utility>

namespace {

constexpr int kMaxFileBytes = 10485760;
constexpr int kMaxDimension = 8192;
constexpr qint64 kMaxPixelsPerFrame = 25000000;
constexpr int kMaxGifFrames = 500;
constexpr qint64 kMaxTotalDecodedPixels = 100000000;

MediaProcessResult failure(int status, const QString& code, const QString& message) {
    MediaProcessResult result;
    result.errorStatus = status;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

MediaProcessResult invalidMedia() {
    return failure(
        422,
        QStringLiteral("invalid_media"),
        QStringLiteral("Attachment must be a valid JPEG, PNG, or animated GIF within supported limits."));
}

bool copySubBlocks(const QByteArray& data, int* position, QByteArray* output) {
    while (true) {
        if (*position >= data.size()) {
            return false;
        }
        const unsigned char length = static_cast<unsigned char>(data.at((*position)++));
        if (output) {
            output->append(static_cast<char>(length));
        }
        if (length == 0) {
            return true;
        }
        if (*position + length > data.size()) {
            return false;
        }
        if (output) {
            output->append(data.mid(*position, length));
        }
        *position += length;
    }
}

bool sanitizeGif(const QByteArray& input, QByteArray* output) {
    if (input.size() < 13) {
        return false;
    }
    const QByteArray header = input.left(6);
    if (header != QByteArrayLiteral("GIF87a") && header != QByteArrayLiteral("GIF89a")) {
        return false;
    }
    const unsigned char packed = static_cast<unsigned char>(input.at(10));
    const int globalTableSize = (packed & 0x80) ? 3 * (1 << ((packed & 0x07) + 1)) : 0;
    const int headerEnd = 13 + globalTableSize;
    if (headerEnd > input.size()) {
        return false;
    }

    output->clear();
    output->append(input.left(headerEnd));
    int position = headerEnd;

    while (position < input.size()) {
        const unsigned char block = static_cast<unsigned char>(input.at(position++));
        if (block == 0x3B) {
            output->append(static_cast<char>(0x3B));
            return true;
        }
        if (block == 0x21) {
            if (position >= input.size()) {
                return false;
            }
            const unsigned char label = static_cast<unsigned char>(input.at(position++));
            if (label == 0xF9) {
                output->append(static_cast<char>(0x21));
                output->append(static_cast<char>(0xF9));
                if (!copySubBlocks(input, &position, output)) {
                    return false;
                }
            } else if (label == 0xFF) {
                if (position >= input.size()) {
                    return false;
                }
                const int identifierLength = static_cast<unsigned char>(input.at(position));
                if (identifierLength < 11 || position + 1 + identifierLength > input.size()) {
                    return false;
                }
                const QByteArray identifier = input.mid(position + 1, 11);
                const bool preserve = identifier == QByteArrayLiteral("NETSCAPE2.0")
                    || identifier == QByteArrayLiteral("ANIMEXTS1.0");
                if (preserve) {
                    output->append(static_cast<char>(0x21));
                    output->append(static_cast<char>(0xFF));
                    if (!copySubBlocks(input, &position, output)) {
                        return false;
                    }
                } else {
                    if (!copySubBlocks(input, &position, nullptr)) {
                        return false;
                    }
                }
            } else {
                if (!copySubBlocks(input, &position, nullptr)) {
                    return false;
                }
            }
            continue;
        }
        if (block == 0x2C) {
            if (position + 9 > input.size()) {
                return false;
            }
            const unsigned char imagePacked = static_cast<unsigned char>(input.at(position + 8));
            const int localTableSize = (imagePacked & 0x80) ? 3 * (1 << ((imagePacked & 0x07) + 1)) : 0;
            const int descriptorEnd = position + 9 + localTableSize + 1;
            if (descriptorEnd > input.size()) {
                return false;
            }
            output->append(static_cast<char>(0x2C));
            output->append(input.mid(position, 9 + localTableSize + 1));
            position = descriptorEnd;
            if (!copySubBlocks(input, &position, output)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return false;
}

bool writePixels(QImageWriter& writer, const QImage& image) {
    // Qt propagates source text through format conversions. Borrow only the pixels
    // for this synchronous write, preserving the palette for indexed PNGs.
    QImage pixels(image.constBits(), image.width(), image.height(), image.bytesPerLine(), image.format());
    if (pixels.isNull()) return false;
    if (image.colorCount()) pixels.setColorTable(image.colorTable());
    return writer.write(pixels);
}

bool encodeJpeg(const QImage& image, int quality, QByteArray* output) {
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly)) {
        return false;
    }
    QImageWriter writer(&buffer, QByteArrayLiteral("jpeg"));
    writer.setQuality(quality);
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    if (rgb.isNull() || !writePixels(writer, rgb)) {
        return false;
    }
    *output = buffer.data();
    return !output->isEmpty();
}

bool encodeStill(const QImage& image, const QByteArray& format, QByteArray* output) {
    if (format == QByteArrayLiteral("jpeg")) {
        return encodeJpeg(image, 90, output);
    }
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly)) {
        return false;
    }
    QImageWriter writer(&buffer, format);
    if (!writePixels(writer, image)) {
        return false;
    }
    *output = buffer.data();
    return !output->isEmpty();
}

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

MediaProcessResult processAttachment(const QByteArray& declaredContentType, const QByteArray& bytes) {
    const QString contentType = declaredContentType.trimmed().toLower();
    QString kind;
    QByteArray expectedFormat;
    if (contentType == QStringLiteral("image/jpeg")) {
        kind = QStringLiteral("jpeg");
        expectedFormat = QByteArrayLiteral("jpeg");
    } else if (contentType == QStringLiteral("image/png")) {
        kind = QStringLiteral("png");
        expectedFormat = QByteArrayLiteral("png");
    } else if (contentType == QStringLiteral("image/gif")) {
        kind = QStringLiteral("gif");
        expectedFormat = QByteArrayLiteral("gif");
    } else {
        return failure(
            415,
            QStringLiteral("unsupported_media"),
            QStringLiteral("Attachment must be JPEG, PNG, or animated GIF."));
    }

    if (bytes.size() > kMaxFileBytes) {
        return failure(
            413,
            QStringLiteral("attachment_too_large"),
            QStringLiteral("Attachment must not exceed 10 MiB."));
    }
    if (bytes.isEmpty()) {
        return invalidMedia();
    }

    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) {
        return invalidMedia();
    }
    const QByteArray detected = QImageReader::imageFormat(&buffer);
    if (detected != expectedFormat) {
        return invalidMedia();
    }
    if (!buffer.seek(0)) {
        return invalidMedia();
    }

    QImageReader reader(&buffer, detected);
    reader.setAutoTransform(true);
    if (!reader.canRead()) {
        return invalidMedia();
    }
    const QSize dimensions = reader.size();
    if (!dimensions.isValid() || dimensions.width() < 1 || dimensions.height() < 1
        || dimensions.width() > kMaxDimension || dimensions.height() > kMaxDimension
        || static_cast<qint64>(dimensions.width()) * dimensions.height() > kMaxPixelsPerFrame) {
        return invalidMedia();
    }

    ProcessedMedia processed;
    processed.kind = kind;
    processed.contentType = contentType;
    processed.width = dimensions.width();
    processed.height = dimensions.height();

    if (kind == QStringLiteral("gif")) {
        const int frameCount = reader.imageCount();
        if (frameCount < 2 || frameCount > kMaxGifFrames) {
            return invalidMedia();
        }
        QImage firstFrame = reader.read();
        if (firstFrame.isNull() || firstFrame.width() < 1 || firstFrame.height() < 1
            || firstFrame.width() > kMaxDimension || firstFrame.height() > kMaxDimension) {
            return invalidMedia();
        }
        qint64 totalPixels = static_cast<qint64>(firstFrame.width()) * firstFrame.height();
        if (totalPixels > kMaxPixelsPerFrame) {
            return invalidMedia();
        }
        for (int index = 1; index < frameCount; ++index) {
            const QImage frame = reader.read();
            if (frame.isNull() || frame.width() < 1 || frame.height() < 1
                || frame.width() > kMaxDimension || frame.height() > kMaxDimension) {
                return invalidMedia();
            }
            const qint64 pixels = static_cast<qint64>(frame.width()) * frame.height();
            if (pixels > kMaxPixelsPerFrame) {
                return invalidMedia();
            }
            totalPixels += pixels;
            if (totalPixels > kMaxTotalDecodedPixels) {
                return invalidMedia();
            }
        }
        if (totalPixels > kMaxTotalDecodedPixels) {
            return invalidMedia();
        }
        if (!sanitizeGif(bytes, &processed.fullBytes)) {
            return invalidMedia();
        }
        if (!encodeJpeg(firstFrame, 80, &processed.previewBytes)) {
            return invalidMedia();
        }
        processed.frameCount = frameCount;
    } else {
        if (reader.imageCount() > 1) {
            return invalidMedia();
        }
        const QImage image = reader.read();
        if (image.isNull()) {
            return invalidMedia();
        }
        const qint64 pixels = static_cast<qint64>(image.width()) * image.height();
        if (image.width() > kMaxDimension || image.height() > kMaxDimension
            || pixels > kMaxPixelsPerFrame) {
            return invalidMedia();
        }
        if (!encodeStill(image, expectedFormat, &processed.fullBytes)) {
            return invalidMedia();
        }
        if (!encodeJpeg(image, 80, &processed.previewBytes)) {
            return invalidMedia();
        }
        processed.width = image.width();
        processed.height = image.height();
        processed.frameCount = 1;
    }

    processed.sizeBytes = processed.fullBytes.size();
    if (processed.sizeBytes < 1 || processed.sizeBytes > kMaxFileBytes) {
        return invalidMedia();
    }

    MediaProcessResult result;
    result.ok = true;
    result.media = std::move(processed);
    return result;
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
