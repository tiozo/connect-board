#pragma once

#include "media.h"

#include <QByteArray>

class QImageReader;

// Checks one attachment type and turns it into the files that are stored.
// To support another type, or store one differently, add or change a subclass and list it in
// mediaProcessorFor(). A new stored type also needs the media checks in 001_initial.sql and the
// contract's MediaInfo.
class MediaProcessor {
public:
    virtual ~MediaProcessor() = default;

    // The image format, which is also the subtype in "image/<format>".
    virtual QByteArray format() const = 0;
    // Applies the checks every type shares, then processImage().
    MediaProcessResult process(const QByteArray& bytes) const;

private:
    // Fills in everything except sizeBytes. Returns false if the attachment is invalid.
    virtual bool processImage(QImageReader& reader, const QByteArray& bytes, ProcessedMedia* media) const = 0;
};

// Null when the type is not supported.
const MediaProcessor* mediaProcessorFor(const QByteArray& declaredContentType);
