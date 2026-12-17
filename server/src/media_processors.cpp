#include "media_processors.h"

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>

#include <array>
#include <utility>

namespace {

constexpr int kMaxFileBytes = 10485760;
constexpr int kMaxDimension = 8192;
constexpr qint64 kMaxPixelsPerFrame = 25000000;
constexpr int kMaxGifFrames = 500;
constexpr qint64 kMaxTotalDecodedPixels = 100000000;

// Stored pictures are copies sized for a phone screen; originals are not kept.
constexpr int kFullEdge = 2048;
constexpr int kPreviewEdge = 480;
constexpr int kFullJpegQuality = 85;
constexpr int kPreviewJpegQuality = 80;
// Screenshots stay well under this as PNG. Photos saved as PNG do not.
constexpr int kMaxPngBytes = 1024 * 1024;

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

bool encode(const QImage& image, const QByteArray& format, int quality, QByteArray* output) {
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly)) {
        return false;
    }
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    if (!writePixels(writer, image)) {
        return false;
    }
    *output = buffer.data();
    return !output->isEmpty();
}

bool encodeJpeg(const QImage& image, int quality, QByteArray* output) {
    const QImage rgb = image.convertToFormat(QImage::Format_RGB888);
    return !rgb.isNull() && encode(rgb, QByteArrayLiteral("jpeg"), quality, output);
}

QSize fitted(const QSize& size, int edge) {
    if (size.width() <= edge && size.height() <= edge) {
        return size;
    }
    // Very narrow pictures would otherwise round down to zero pixels.
    return size.scaled(edge, edge, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
}

bool encodePreview(const QImage& image, QByteArray* output) {
    const QSize size = fitted(image.size(), kPreviewEdge);
    return encodeJpeg(
        size == image.size() ? image : image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation),
        kPreviewJpegQuality,
        output);
}

bool withinLimits(const QSize& size) {
    return size.width() >= 1 && size.height() >= 1 && size.width() <= kMaxDimension && size.height() <= kMaxDimension
        && static_cast<qint64>(size.width()) * size.height() <= kMaxPixelsPerFrame;
}

bool hasTransparentPixels(const QImage& image) {
    if (!image.hasAlphaChannel()) {
        return false;
    }
    const QImage pixels = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < pixels.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
        for (int x = 0; x < pixels.width(); ++x) {
            if (qAlpha(line[x]) != 255) {
                return true;
            }
        }
    }
    return false;
}

class StillProcessor : public MediaProcessor {
protected:
    // Sets kind, contentType and fullBytes. The image already has its final size.
    virtual bool encodeFull(const QImage& image, ProcessedMedia* media) const = 0;

    static bool storeJpeg(const QImage& image, ProcessedMedia* media) {
        media->kind = QStringLiteral("jpeg");
        media->contentType = QStringLiteral("image/jpeg");
        return encodeJpeg(image, kFullJpegQuality, &media->fullBytes);
    }

private:
    bool processImage(QImageReader& reader, const QByteArray&, ProcessedMedia* media) const final {
        if (reader.imageCount() > 1) {
            return false;
        }
        // Scaling while reading keeps large photos from being held in memory at full size.
        const QSize original = reader.size();
        const QSize size = fitted(original, kFullEdge);
        if (size != original) {
            reader.setScaledSize(size);
        }
        const QImage image = reader.read();
        if (image.isNull() || !encodeFull(image, media) || !encodePreview(image, &media->previewBytes)) {
            return false;
        }
        media->width = image.width();
        media->height = image.height();
        media->frameCount = 1;
        return true;
    }
};

class JpegProcessor final : public StillProcessor {
public:
    QByteArray format() const override { return QByteArrayLiteral("jpeg"); }

private:
    bool encodeFull(const QImage& image, ProcessedMedia* media) const override {
        return storeJpeg(image, media);
    }
};

class PngProcessor final : public StillProcessor {
public:
    QByteArray format() const override { return QByteArrayLiteral("png"); }

private:
    bool encodeFull(const QImage& image, ProcessedMedia* media) const override {
        media->kind = QStringLiteral("png");
        media->contentType = QStringLiteral("image/png");
        if (!encode(image, format(), -1, &media->fullBytes)) {
            return false;
        }
        if (media->fullBytes.size() <= kMaxPngBytes || hasTransparentPixels(image)) {
            return true;
        }
        ProcessedMedia photo;
        if (storeJpeg(image, &photo) && photo.fullBytes.size() < media->fullBytes.size()) {
            *media = std::move(photo);
        }
        return true;
    }
};

class GifProcessor final : public MediaProcessor {
public:
    QByteArray format() const override { return QByteArrayLiteral("gif"); }

private:
    bool processImage(QImageReader& reader, const QByteArray& bytes, ProcessedMedia* media) const override {
        const int frameCount = reader.imageCount();
        if (frameCount < 2 || frameCount > kMaxGifFrames) {
            return false;
        }
        media->width = reader.size().width();
        media->height = reader.size().height();
        media->frameCount = frameCount;
        media->kind = QStringLiteral("gif");
        media->contentType = QStringLiteral("image/gif");

        qint64 totalPixels = 0;
        for (int index = 0; index < frameCount; ++index) {
            const QImage frame = reader.read();
            if (frame.isNull() || !withinLimits(frame.size())) {
                return false;
            }
            totalPixels += static_cast<qint64>(frame.width()) * frame.height();
            if (totalPixels > kMaxTotalDecodedPixels) {
                return false;
            }
            if (index == 0 && !encodePreview(frame, &media->previewBytes)) {
                return false;
            }
        }
        return sanitizeGif(bytes, &media->fullBytes);
    }
};

}

MediaProcessResult MediaProcessor::process(const QByteArray& bytes) const {
    if (bytes.size() > kMaxFileBytes) {
        return failure(
            413,
            QStringLiteral("attachment_too_large"),
            QStringLiteral("Attachment must not exceed 10 MiB."));
    }

    QBuffer buffer;
    buffer.setData(bytes);
    if (bytes.isEmpty() || !buffer.open(QIODevice::ReadOnly) || QImageReader::imageFormat(&buffer) != format()
        || !buffer.seek(0)) {
        return invalidMedia();
    }
    QImageReader reader(&buffer, format());
    reader.setAutoTransform(true);
    if (!reader.canRead() || !withinLimits(reader.size())) {
        return invalidMedia();
    }

    MediaProcessResult result;
    if (!processImage(reader, bytes, &result.media)) {
        return invalidMedia();
    }
    result.media.sizeBytes = static_cast<int>(result.media.fullBytes.size());
    if (result.media.sizeBytes < 1 || result.media.sizeBytes > kMaxFileBytes) {
        return invalidMedia();
    }
    result.ok = true;
    return result;
}

const MediaProcessor* mediaProcessorFor(const QByteArray& declaredContentType) {
    static const JpegProcessor jpeg;
    static const PngProcessor png;
    static const GifProcessor gif;
    static const std::array<const MediaProcessor*, 3> processors{&jpeg, &png, &gif};

    const QByteArray contentType = declaredContentType.trimmed().toLower();
    for (const MediaProcessor* processor : processors) {
        if (contentType == QByteArrayLiteral("image/") + processor->format()) {
            return processor;
        }
    }
    return nullptr;
}

MediaProcessResult processAttachment(const QByteArray& declaredContentType, const QByteArray& bytes) {
    const MediaProcessor* processor = mediaProcessorFor(declaredContentType);
    if (!processor) {
        return failure(
            415,
            QStringLiteral("unsupported_media"),
            QStringLiteral("Attachment must be JPEG, PNG, or animated GIF."));
    }
    return processor->process(bytes);
}
