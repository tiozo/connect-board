#pragma once

#include <QByteArray>
#include <QString>
#include <vector>

struct MultipartPart {
    QString name;
    QString filename;
    QByteArray contentType;
    QByteArray data;
};

struct MultipartParseResult {
    bool ok = false;
    QString error;
    std::vector<MultipartPart> parts;
};

MultipartParseResult parseMultipartFormData(const QByteArray& contentType, const QByteArray& body);
