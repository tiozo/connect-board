#include "ApiClient.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUuid>

namespace {

QVariantMap accountSummary(const QJsonObject& object)
{
    QVariantMap summary;
    summary.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
    summary.insert(QStringLiteral("displayName"), object.value(QStringLiteral("displayName")).toString());
    return summary;
}

}

ApiClient::ApiClient(QObject* parent)
    : QObject(parent) {}

void ApiClient::signIn(const QString& baseUrl, const QString& token)
{
    QString normalized = baseUrl.trimmed();
    while (normalized.endsWith(QLatin1Char('/'))) {
        normalized.chop(1);
    }
    const QString trimmedToken = token.trimmed();
    if (!normalized.startsWith(QStringLiteral("http://")) && !normalized.startsWith(QStringLiteral("https://"))) {
        setError(QStringLiteral("Enter a valid HTTP or HTTPS server URL."));
        return;
    }
    if (trimmedToken.isEmpty()) {
        setError(QStringLiteral("Enter an access token."));
        return;
    }

    ++generation_;
    abortReplies();
    baseUrl_ = normalized;
    token_ = trimmedToken.toUtf8();
    accountId_.clear();
    displayName_.clear();
    email_.clear();
    friends_.clear();
    invitations_.clear();
    previewCache_.clear();
    mediaCache_.clear();
    pendingKey_.clear();
    pendingRecipient_.clear();
    pendingNote_.clear();
    pendingAttachmentPath_.clear();
    pendingFingerprint_.clear();
    setSendStatus(QStringLiteral("idle"));
    setError(QString());
    emit accountChanged();
    emit friendsChanged();
    emit invitationsChanged();
    refreshAccount();
}

void ApiClient::signOut()
{
    ++generation_;
    abortReplies();
    token_.clear();
    accountId_.clear();
    displayName_.clear();
    email_.clear();
    friends_.clear();
    invitations_.clear();
    previewCache_.clear();
    mediaCache_.clear();
    pendingKey_.clear();
    pendingRecipient_.clear();
    pendingNote_.clear();
    pendingAttachmentPath_.clear();
    pendingFingerprint_.clear();
    setSendStatus(QStringLiteral("idle"));
    setError(QString());
    emit accountChanged();
    emit friendsChanged();
    emit invitationsChanged();
}

void ApiClient::refreshAccount()
{
    if (token_.isEmpty()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/me"),
        {},
        QStringLiteral("account"),
        [this](const ApiReply& reply) {
            if (reply.status == 200) {
                accountId_ = reply.json.value(QStringLiteral("id")).toString();
                email_ = reply.json.value(QStringLiteral("email")).toString();
                displayName_ = reply.json.value(QStringLiteral("displayName")).toString();
                setError(QString());
                emit accountChanged();
                loadFriends();
                loadInvitations();
                return;
            }
            if (reply.status == 401) {
                token_.clear();
                accountId_.clear();
                displayName_.clear();
                email_.clear();
                emit accountChanged();
            }
            reportError(QStringLiteral("account"), reply);
        });
}

void ApiClient::loadFriends()
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/friends"),
        {},
        QStringLiteral("friends"),
        [this](const ApiReply& reply) {
            if (reply.status != 200) {
                reportError(QStringLiteral("friends"), reply);
                return;
            }
            QVariantList items;
            const QJsonArray array = reply.json.value(QStringLiteral("items")).toArray();
            for (const QJsonValue& value : array) {
                const QJsonObject object = value.toObject();
                const QJsonObject friendObj = object.value(QStringLiteral("friend")).toObject();
                QVariantMap item;
                item.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("accountId"), friendObj.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("displayName"), friendObj.value(QStringLiteral("displayName")).toString());
                item.insert(QStringLiteral("friendsSince"), object.value(QStringLiteral("friendsSince")).toString());
                items.append(item);
            }
            friends_ = items;
            emit friendsChanged();
        });
}

void ApiClient::loadInvitations()
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/invitations"),
        {},
        QStringLiteral("invitations"),
        [this](const ApiReply& reply) {
            if (reply.status != 200) {
                reportError(QStringLiteral("invitations"), reply);
                return;
            }
            QVariantList items;
            const QJsonArray array = reply.json.value(QStringLiteral("items")).toArray();
            for (const QJsonValue& value : array) {
                const QJsonObject object = value.toObject();
                QVariantMap item;
                item.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("code"), object.value(QStringLiteral("code")).toString());
                item.insert(QStringLiteral("status"), object.value(QStringLiteral("status")).toString());
                item.insert(QStringLiteral("createdAt"), object.value(QStringLiteral("createdAt")).toString());
                item.insert(QStringLiteral("expiresAt"), object.value(QStringLiteral("expiresAt")).toString());
                items.append(item);
            }
            invitations_ = items;
            emit invitationsChanged();
        });
}

void ApiClient::createInvitation()
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations"),
        {},
        QStringLiteral("invitation-create"),
        [this](const ApiReply& reply) {
            if (reply.status != 201) {
                reportError(QStringLiteral("invitation-create"), reply);
                return;
            }
            QVariantMap item;
            item.insert(QStringLiteral("id"), reply.json.value(QStringLiteral("id")).toString());
            item.insert(QStringLiteral("code"), reply.json.value(QStringLiteral("code")).toString());
            item.insert(QStringLiteral("status"), reply.json.value(QStringLiteral("status")).toString());
            item.insert(QStringLiteral("createdAt"), reply.json.value(QStringLiteral("createdAt")).toString());
            item.insert(QStringLiteral("expiresAt"), reply.json.value(QStringLiteral("expiresAt")).toString());
            invitations_.prepend(item);
            emit invitationsChanged();
            emit invitationCreated(item.value(QStringLiteral("code")).toString());
        });
}

void ApiClient::cancelInvitation(const QString& invitationId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(invitationId))),
        {},
        QStringLiteral("invitation-cancel"),
        [this, invitationId](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("invitation-cancel"), reply);
                return;
            }
            for (int index = 0; index < invitations_.size(); ++index) {
                if (invitations_.at(index).toMap().value(QStringLiteral("id")).toString() == invitationId) {
                    invitations_.removeAt(index);
                    break;
                }
            }
            emit invitationsChanged();
        });
}

void ApiClient::previewInvitation(const QString& code)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        QJsonObject{{QStringLiteral("code"), code}},
        QStringLiteral("invitation-preview"),
        [this, code](const ApiReply& reply) {
            if (reply.status != 200) {
                emit invitationPreviewed(false, QString(), QString(), code);
                reportError(QStringLiteral("invitation-preview"), reply);
                return;
            }
            const QJsonObject inviter = reply.json.value(QStringLiteral("inviter")).toObject();
            emit invitationPreviewed(
                true,
                inviter.value(QStringLiteral("displayName")).toString(),
                reply.json.value(QStringLiteral("expiresAt")).toString(),
                code);
        });
}

void ApiClient::acceptInvitation(const QString& code)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        QJsonObject{{QStringLiteral("code"), code}},
        QStringLiteral("invitation-accept"),
        [this](const ApiReply& reply) {
            if (reply.status != 201) {
                reportError(QStringLiteral("invitation-accept"), reply);
                return;
            }
            const QJsonObject friendObj = reply.json.value(QStringLiteral("friend")).toObject();
            emit invitationAccepted(friendObj.value(QStringLiteral("displayName")).toString());
            loadFriends();
        });
}

void ApiClient::removeFriend(const QString& accountId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(accountId))),
        {},
        QStringLiteral("friend-remove"),
        [this, accountId](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("friend-remove"), reply);
                return;
            }
            for (int index = 0; index < friends_.size(); ++index) {
                if (friends_.at(index).toMap().value(QStringLiteral("accountId")).toString() == accountId) {
                    friends_.removeAt(index);
                    break;
                }
            }
            emit friendsChanged();
        });
}

void ApiClient::blockAccount(const QString& accountId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        QJsonObject{{QStringLiteral("accountId"), accountId}},
        QStringLiteral("block"),
        [this, accountId](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("block"), reply);
                return;
            }
            for (int index = 0; index < friends_.size(); ++index) {
                if (friends_.at(index).toMap().value(QStringLiteral("accountId")).toString() == accountId) {
                    friends_.removeAt(index);
                    break;
                }
            }
            emit friendsChanged();
        });
}

void ApiClient::unblockAccount(const QString& accountId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(accountId))),
        {},
        QStringLiteral("unblock"),
        [this](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("unblock"), reply);
            }
        });
}

void ApiClient::loadReceived(const QString& cursor)
{
    if (!signedIn()) {
        return;
    }
    QString path = QStringLiteral("/v1/posts/received?limit=24");
    if (!cursor.isEmpty()) {
        path += QStringLiteral("&cursor=") + QString::fromLatin1(QUrl::toPercentEncoding(cursor));
    }
    requestJson(
        QByteArrayLiteral("GET"),
        path,
        {},
        QStringLiteral("received"),
        [this](const ApiReply& reply) {
            if (reply.status != 200) {
                reportError(QStringLiteral("received"), reply);
                return;
            }
            QVariantList items;
            const QJsonArray array = reply.json.value(QStringLiteral("items")).toArray();
            for (const QJsonValue& value : array) {
                const QJsonObject object = value.toObject();
                const QJsonObject sender = object.value(QStringLiteral("sender")).toObject();
                const QJsonValue notePreview = object.value(QStringLiteral("notePreview"));
                QVariantMap item;
                item.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("senderId"), sender.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("sender"), sender.value(QStringLiteral("displayName")).toString());
                item.insert(QStringLiteral("createdAt"), object.value(QStringLiteral("createdAt")).toString());
                item.insert(QStringLiteral("time"), formatTime(object.value(QStringLiteral("createdAt")).toString()));
                item.insert(QStringLiteral("note"), notePreview.isString() ? notePreview.toString() : QString());
                item.insert(QStringLiteral("notePreview"), notePreview.isString() ? notePreview.toString() : QString());
                const QVariantMap media = mediaMap(object.value(QStringLiteral("media")));
                item.insert(QStringLiteral("media"), media);
                if (!media.isEmpty()) {
                    item.insert(QStringLiteral("isGif"), media.value(QStringLiteral("kind")).toString() == QStringLiteral("gif"));
                    item.insert(QStringLiteral("mediaContentType"), media.value(QStringLiteral("contentType")).toString());
                }
                items.append(item);
            }
            const QJsonValue next = reply.json.value(QStringLiteral("nextCursor"));
            emit receivedPage(items, next.isString() ? next.toString() : QString());
        });
}

void ApiClient::loadSent(const QString& cursor)
{
    if (!signedIn()) {
        return;
    }
    QString path = QStringLiteral("/v1/posts/sent?limit=24");
    if (!cursor.isEmpty()) {
        path += QStringLiteral("&cursor=") + QString::fromLatin1(QUrl::toPercentEncoding(cursor));
    }
    requestJson(
        QByteArrayLiteral("GET"),
        path,
        {},
        QStringLiteral("sent"),
        [this](const ApiReply& reply) {
            if (reply.status != 200) {
                reportError(QStringLiteral("sent"), reply);
                return;
            }
            QVariantList items;
            const QJsonArray array = reply.json.value(QStringLiteral("items")).toArray();
            for (const QJsonValue& value : array) {
                const QJsonObject object = value.toObject();
                const QJsonObject recipient = object.value(QStringLiteral("recipient")).toObject();
                const QJsonValue notePreview = object.value(QStringLiteral("notePreview"));
                QVariantMap item;
                item.insert(QStringLiteral("id"), object.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("recipientId"), recipient.value(QStringLiteral("id")).toString());
                item.insert(QStringLiteral("recipient"), recipient.value(QStringLiteral("displayName")).toString());
                item.insert(QStringLiteral("createdAt"), object.value(QStringLiteral("createdAt")).toString());
                item.insert(QStringLiteral("time"), formatTime(object.value(QStringLiteral("createdAt")).toString()));
                item.insert(QStringLiteral("note"), notePreview.isString() ? notePreview.toString() : QString());
                item.insert(QStringLiteral("notePreview"), notePreview.isString() ? notePreview.toString() : QString());
                item.insert(QStringLiteral("media"), mediaMap(object.value(QStringLiteral("media"))));
                items.append(item);
            }
            const QJsonValue next = reply.json.value(QStringLiteral("nextCursor"));
            emit sentPage(items, next.isString() ? next.toString() : QString());
        });
}

void ApiClient::fetchPost(const QString& postId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/posts/%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(postId))),
        {},
        QStringLiteral("post-detail"),
        [this, postId](const ApiReply& reply) {
            if (reply.status != 200) {
                reportError(QStringLiteral("post-detail"), reply);
                return;
            }
            const QJsonObject sender = reply.json.value(QStringLiteral("sender")).toObject();
            const QJsonObject recipient = reply.json.value(QStringLiteral("recipient")).toObject();
            const QJsonValue note = reply.json.value(QStringLiteral("note"));
            const QVariantMap media = mediaMap(reply.json.value(QStringLiteral("media")));
            QVariantMap post;
            post.insert(QStringLiteral("id"), reply.json.value(QStringLiteral("id")).toString());
            post.insert(QStringLiteral("senderId"), sender.value(QStringLiteral("id")).toString());
            post.insert(QStringLiteral("sender"), sender.value(QStringLiteral("displayName")).toString());
            post.insert(QStringLiteral("recipientId"), recipient.value(QStringLiteral("id")).toString());
            post.insert(QStringLiteral("recipient"), recipient.value(QStringLiteral("displayName")).toString());
            post.insert(QStringLiteral("createdAt"), reply.json.value(QStringLiteral("createdAt")).toString());
            post.insert(QStringLiteral("time"), formatTime(reply.json.value(QStringLiteral("createdAt")).toString()));
            post.insert(QStringLiteral("note"), note.isString() ? note.toString() : QString());
            post.insert(QStringLiteral("media"), media);
            if (!media.isEmpty()) {
                post.insert(QStringLiteral("isGif"), media.value(QStringLiteral("kind")).toString() == QStringLiteral("gif"));
                post.insert(QStringLiteral("mediaContentType"), media.value(QStringLiteral("contentType")).toString());
            }
            emit postDetailReady(postId, post);
        });
}

void ApiClient::fetchPreview(const QString& postId)
{
    if (!signedIn()) {
        return;
    }
    if (previewCache_.contains(postId)) {
        emit previewReady(postId, previewCache_.value(postId));
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/posts/%1/preview").arg(QString::fromLatin1(QUrl::toPercentEncoding(postId))),
        {},
        QStringLiteral("preview"),
        [this, postId](const ApiReply& reply) {
            if (reply.status != 200 || !reply.contentType.startsWith(QByteArrayLiteral("image/"))) {
                if (reply.status != 404) {
                    reportError(QStringLiteral("preview"), reply);
                }
                return;
            }
            const QString dataUrl = QStringLiteral("data:%1;base64,%2")
                .arg(QString::fromLatin1(reply.contentType), QString::fromLatin1(reply.raw.toBase64()));
            previewCache_.insert(postId, dataUrl);
            emit previewReady(postId, dataUrl);
        });
}

void ApiClient::fetchMedia(const QString& postId)
{
    if (!signedIn()) {
        return;
    }
    if (mediaCache_.contains(postId)) {
        const QString contentType = mediaCache_.value(postId).section(QLatin1Char(','), 0, 0).mid(5);
        emit mediaReady(postId, contentType, mediaCache_.value(postId));
        return;
    }
    requestJson(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/posts/%1/media").arg(QString::fromLatin1(QUrl::toPercentEncoding(postId))),
        {},
        QStringLiteral("media"),
        [this, postId](const ApiReply& reply) {
            if (reply.status != 200 || reply.contentType.isEmpty()) {
                if (reply.status != 404) {
                    reportError(QStringLiteral("media"), reply);
                }
                return;
            }
            const QString dataUrl = QStringLiteral("data:%1;base64,%2")
                .arg(QString::fromLatin1(reply.contentType), QString::fromLatin1(reply.raw.toBase64()));
            mediaCache_.insert(postId, dataUrl);
            emit mediaReady(postId, QString::fromLatin1(reply.contentType), dataUrl);
        });
}

void ApiClient::sendPost(const QString& recipientId, const QString& note, const QString& attachmentPath)
{
    if (!signedIn()) {
        setError(QStringLiteral("Sign in before sending."));
        return;
    }

    QByteArray attachmentBytes;
    QString attachmentName;
    QByteArray attachmentType;
    if (!attachmentPath.trimmed().isEmpty()) {
        QFile file(attachmentPath.trimmed());
        if (!file.open(QIODevice::ReadOnly)) {
            setSendStatus(QStringLiteral("failed"));
            setError(QStringLiteral("Unable to read the selected attachment."));
            return;
        }
        attachmentBytes = file.readAll();
        file.close();
        attachmentName = QFileInfo(attachmentPath.trimmed()).fileName();
        attachmentType = attachmentContentType(attachmentPath.trimmed()).toUtf8();
    }

    QCryptographicHash fingerprintHash(QCryptographicHash::Sha256);
    fingerprintHash.addData(recipientId.toUtf8());
    fingerprintHash.addData(QByteArray(1, '\0'));
    fingerprintHash.addData(note.toUtf8());
    fingerprintHash.addData(QByteArray(1, '\0'));
    fingerprintHash.addData(attachmentBytes);
    const QByteArray fingerprint = fingerprintHash.result();

    if (pendingKey_.isEmpty() || pendingFingerprint_ != fingerprint) {
        pendingKey_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        pendingFingerprint_ = fingerprint;
    }
    pendingRecipient_ = recipientId;
    pendingNote_ = note;
    pendingAttachmentPath_ = attachmentPath;

    const QByteArray boundary = QByteArrayLiteral("----ConnectBoardBoundary")
        + QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1();
    QByteArray body;
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
    body += QByteArrayLiteral("Content-Disposition: form-data; name=\"recipientId\"\r\n\r\n");
    body += recipientId.toUtf8() + QByteArrayLiteral("\r\n");
    if (!note.isEmpty()) {
        body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
        body += QByteArrayLiteral("Content-Disposition: form-data; name=\"note\"\r\n\r\n");
        body += note.toUtf8() + QByteArrayLiteral("\r\n");
    }
    if (!attachmentBytes.isEmpty()) {
        body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
        body += QByteArrayLiteral("Content-Disposition: form-data; name=\"attachment\"; filename=\"")
            + attachmentName.toUtf8().replace('"', QByteArrayLiteral("_")) + QByteArrayLiteral("\"\r\n");
        body += QByteArrayLiteral("Content-Type: ") + attachmentType + QByteArrayLiteral("\r\n\r\n");
        body += attachmentBytes + QByteArrayLiteral("\r\n");
    }
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("--\r\n");

    setSendStatus(QStringLiteral("pending"));
    setError(QString());

    QNetworkReply* reply = startRequest(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/posts"),
        body,
        QByteArrayLiteral("multipart/form-data; boundary=") + boundary,
        pendingKey_.toUtf8(),
        [this](const ApiReply& response) {
            if (response.status == 201 || response.status == 200) {
                const QString postId = response.json.value(QStringLiteral("id")).toString();
                setSendStatus(QStringLiteral("success"));
                pendingKey_.clear();
                pendingFingerprint_.clear();
                emit sendSucceeded(postId, response.status == 200);
                return;
            }
            if (response.status == 409) {
                pendingKey_.clear();
                pendingFingerprint_.clear();
            }
            setSendStatus(QStringLiteral("failed"));
            reportError(QStringLiteral("send"), response);
        });
    if (!reply) {
        setSendStatus(QStringLiteral("failed"));
        setError(QStringLiteral("Unable to start the send request."));
    }
}

void ApiClient::retrySend()
{
    if (pendingRecipient_.isEmpty() && pendingNote_.isEmpty() && pendingAttachmentPath_.isEmpty()) {
        return;
    }
    sendPost(pendingRecipient_, pendingNote_, pendingAttachmentPath_);
}

void ApiClient::hidePost(const QString& postId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/posts/%1/hide").arg(QString::fromLatin1(QUrl::toPercentEncoding(postId))),
        {},
        QStringLiteral("hide"),
        [this, postId](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("hide"), reply);
                return;
            }
            emit postHidden(postId);
        });
}

void ApiClient::retractPost(const QString& postId)
{
    if (!signedIn()) {
        return;
    }
    requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/posts/%1/retract").arg(QString::fromLatin1(QUrl::toPercentEncoding(postId))),
        {},
        QStringLiteral("retract"),
        [this, postId](const ApiReply& reply) {
            if (reply.status != 204) {
                reportError(QStringLiteral("retract"), reply);
                return;
            }
            emit postRetracted(postId);
        });
}

void ApiClient::clearError()
{
    setError(QString());
}

QNetworkReply* ApiClient::startRequest(
    const QByteArray& method,
    const QString& path,
    const QByteArray& body,
    const QByteArray& contentType,
    const QByteArray& idempotencyKey,
    const ReplyHandler& handler)
{
    if (baseUrl_.isEmpty() || token_.isEmpty()) {
        return nullptr;
    }
    QNetworkRequest request(QUrl(baseUrl_ + path));
    request.setRawHeader(QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + token_);
    request.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json"));
    if (!contentType.isEmpty()) {
        request.setRawHeader(QByteArrayLiteral("Content-Type"), contentType);
    }
    if (!idempotencyKey.isEmpty()) {
        request.setRawHeader(QByteArrayLiteral("Idempotency-Key"), idempotencyKey);
    }

    QNetworkReply* reply = nullptr;
    if (method == QByteArrayLiteral("GET")) {
        reply = network_.get(request);
    } else if (method == QByteArrayLiteral("DELETE")) {
        reply = network_.deleteResource(request);
    } else if (method == QByteArrayLiteral("POST")) {
        reply = network_.post(request, body);
    } else {
        reply = network_.sendCustomRequest(request, method, body);
    }
    if (!reply) {
        return nullptr;
    }

    replies_.insert(reply);
    const quint64 generation = generation_;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, handler]() {
        replies_.remove(reply);
        ApiReply result;
        if (generation == generation_) {
            const QVariant status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
            result.status = status.isValid() ? status.toInt() : 0;
            result.raw = reply->readAll();
            result.contentType = reply->rawHeader(QByteArrayLiteral("Content-Type"));
            if (reply->error() != QNetworkReply::NoError && result.status == 0) {
                result.networkError = reply->errorString();
            }
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(result.raw, &error);
            if (error.error == QJsonParseError::NoError && document.isObject()) {
                result.json = document.object();
            }
        }
        reply->deleteLater();
        if (generation != generation_) {
            return;
        }
        if (handler) {
            handler(result);
        }
    });
    return reply;
}

void ApiClient::requestJson(
    const QByteArray& method,
    const QString& path,
    const QJsonObject& body,
    const QString& operation,
    const ReplyHandler& handler)
{
    if (baseUrl_.isEmpty() || token_.isEmpty()) {
        return;
    }
    const QByteArray data = body.isEmpty()
        ? QByteArray()
        : QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply* reply = startRequest(
        method,
        path,
        data,
        (method == QByteArrayLiteral("POST") || !body.isEmpty())
            ? QByteArrayLiteral("application/json")
            : QByteArray(),
        QByteArray(),
        handler);
    if (!reply) {
        ApiReply failure;
        reportError(operation, failure);
    }
}

void ApiClient::reportError(const QString& operation, const ApiReply& reply)
{
    QString code = reply.json.value(QStringLiteral("code")).toString();
    if (code.isEmpty()) {
        code = reply.status == 0 ? QStringLiteral("network_error") : QStringLiteral("request_failed");
    }
    QString message = reply.json.value(QStringLiteral("message")).toString();
    if (message.isEmpty()) {
        if (reply.status == 0) {
            message = reply.networkError.isEmpty()
                ? QStringLiteral("Unable to reach the server.")
                : reply.networkError;
        } else {
            message = QStringLiteral("Request failed.");
        }
    }
    setError(message);
    emit errorOccurred(operation, code, message);
}

void ApiClient::setError(const QString& message)
{
    if (lastError_ == message) {
        return;
    }
    lastError_ = message;
    emit lastErrorChanged();
}

void ApiClient::setSendStatus(const QString& status)
{
    if (sendStatus_ == status) {
        return;
    }
    sendStatus_ = status;
    emit sendStatusChanged();
}

void ApiClient::abortReplies()
{
    const QSet<QNetworkReply*> replies = replies_;
    replies_.clear();
    for (QNetworkReply* reply : replies) {
        reply->abort();
    }
}

QVariantMap ApiClient::mediaMap(const QJsonValue& value)
{
    QVariantMap media;
    if (!value.isObject()) {
        return media;
    }
    const QJsonObject object = value.toObject();
    media.insert(QStringLiteral("kind"), object.value(QStringLiteral("kind")).toString());
    media.insert(QStringLiteral("contentType"), object.value(QStringLiteral("contentType")).toString());
    media.insert(QStringLiteral("sizeBytes"), object.value(QStringLiteral("sizeBytes")).toInt());
    media.insert(QStringLiteral("width"), object.value(QStringLiteral("width")).toInt());
    media.insert(QStringLiteral("height"), object.value(QStringLiteral("height")).toInt());
    media.insert(QStringLiteral("frameCount"), object.value(QStringLiteral("frameCount")).toInt());
    media.insert(QStringLiteral("previewPath"), object.value(QStringLiteral("previewPath")).toString());
    media.insert(QStringLiteral("mediaPath"), object.value(QStringLiteral("mediaPath")).toString());
    return media;
}

QString ApiClient::formatTime(const QString& iso)
{
    QDateTime parsed = QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (!parsed.isValid()) {
        parsed = QDateTime::fromString(iso, Qt::ISODate);
    }
    if (!parsed.isValid()) {
        return iso;
    }
    return parsed.toLocalTime().toString(QStringLiteral("hh:mm"));
}

QString ApiClient::attachmentContentType(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg")) {
        return QStringLiteral("image/jpeg");
    }
    if (suffix == QStringLiteral("png")) {
        return QStringLiteral("image/png");
    }
    if (suffix == QStringLiteral("gif")) {
        return QStringLiteral("image/gif");
    }
    return QStringLiteral("application/octet-stream");
}
