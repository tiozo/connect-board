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

// How much one account may send in any 24 hours.
struct SendLimits {
    int posts = 100;
    qint64 mediaBytes = 200 * 1024 * 1024;
};

class PostService {
public:
    PostService(QByteArray cursorSecret, QString mediaRoot, SendLimits limits = {});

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
    SendLimits limits_;
};
