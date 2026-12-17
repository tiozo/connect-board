#pragma once

#include "api_result.h"
#include "cursor.h"
#include "database.h"
#include "identity.h"
#include "media.h"

#include <QByteArray>
#include <QString>
#include <optional>

struct SendPostInput {
    QString idempotencyKey;
    QString recipientId;
    std::optional<QString> note;
    bool hasAttachment = false;
    QByteArray attachmentBytes;
    QByteArray attachmentContentType;
    QString attachmentFilename;
};

class PostService {
public:
    PostService(QByteArray cursorSecret, QString mediaRoot);

    ApiResult createPost(PgConnection& connection, const Account& caller, const SendPostInput& input);
    ApiResult listReceived(PgConnection& connection, const Account& caller, int limit, const QString& cursor);
    ApiResult listSent(PgConnection& connection, const Account& caller, int limit, const QString& cursor);
    ApiResult getPost(PgConnection& connection, const Account& caller, const QString& postId);
    ApiResult getPostPreview(PgConnection& connection, const Account& caller, const QString& postId);
    ApiResult getPostMedia(PgConnection& connection, const Account& caller, const QString& postId);
    ApiResult hidePost(PgConnection& connection, const Account& caller, const QString& postId);
    ApiResult retractPost(PgConnection& connection, const Account& caller, const QString& postId);

private:
    CursorCodec cursorCodec_;
    MediaStorage storage_;
};
