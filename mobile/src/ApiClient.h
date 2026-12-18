#pragma once

#include "DeviceKey.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

class QNetworkReply;
class QNetworkRequest;

class ApiClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString baseUrl READ baseUrl NOTIFY accountChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY accountChanged)
    Q_PROPERTY(QString accountId READ accountId NOTIFY accountChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY accountChanged)
    // This device has an account on baseUrl, whether or not it is signed in now.
    Q_PROPERTY(bool joined READ joined NOTIFY accountChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectingChanged)
    Q_PROPERTY(QVariantList friends READ friends NOTIFY friendsChanged)
    Q_PROPERTY(QVariantList blocks READ blocks NOTIFY blocksChanged)
    Q_PROPERTY(QVariantList invitations READ invitations NOTIFY invitationsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString sendStatus READ sendStatus NOTIFY sendStatusChanged)

public:
    // The folder holds the device key and the server address. It must be private to the app.
    explicit ApiClient(const QString& folder, QObject* parent = nullptr);
    ApiClient(std::unique_ptr<DeviceKey> key, const QString& folder, QObject* parent = nullptr);
    ~ApiClient() override;

    QString baseUrl() const { return baseUrl_; }
    bool signedIn() const { return !token_.isEmpty() && !accountId_.isEmpty(); }
    QString accountId() const { return accountId_; }
    QString displayName() const { return displayName_; }
    bool joined() const { return joined_; }
    bool connecting() const { return connecting_; }
    QVariantList friends() const { return friends_; }
    QVariantList blocks() const { return blocks_; }
    QVariantList invitations() const { return invitations_; }
    QString lastError() const { return lastError_; }
    QString sendStatus() const { return sendStatus_; }

    // Scheme, host and port, as the server writes its own address. Empty when unusable.
    static QString normalizedUrl(const QString& url);
    // Signs in on launch, unless this device never joined or was signed out.
    void start();
    Q_INVOKABLE void join(const QString& baseUrl, const QString& inviteCode, const QString& nickname);
    Q_INVOKABLE void signIn(const QString& baseUrl);
    // Clears private data but keeps the device key, so signing in again needs no code.
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void deleteAccount();
    Q_INVOKABLE void loadFriends();
    Q_INVOKABLE void loadBlocks();
    Q_INVOKABLE void loadInvitations();
    Q_INVOKABLE void createInvitation();
    Q_INVOKABLE void cancelInvitation(const QString& invitationId);
    Q_INVOKABLE void previewInvitation(const QString& code);
    Q_INVOKABLE void acceptInvitation(const QString& code);
    Q_INVOKABLE void removeFriend(const QString& accountId);
    Q_INVOKABLE void blockAccount(const QString& accountId);
    Q_INVOKABLE void unblockAccount(const QString& accountId);
    Q_INVOKABLE void loadReceived(const QString& cursor = QString());
    Q_INVOKABLE void loadSent(const QString& cursor = QString());
    Q_INVOKABLE void fetchPost(const QString& postId);
    Q_INVOKABLE void fetchPreview(const QString& postId);
    Q_INVOKABLE void fetchMedia(const QString& postId);
    // Reads a pasted invite link or plain code: { server, code }. The server is empty for a code.
    Q_INVOKABLE QVariantMap readInvite(const QString& text) const;
    Q_INVOKABLE QString inviteQrCode(const QString& code) const;
    // Describes a picked file: { ok, error, name, sizeBytes }.
    Q_INVOKABLE QVariantMap inspectAttachment(const QString& path) const;
    // Notes are limited by Unicode code points, not UTF-16 units.
    Q_INVOKABLE int noteLength(const QString& note) const;
    Q_INVOKABLE void sendPost(const QString& recipientId, const QString& note, const QString& attachmentPath);
    Q_INVOKABLE void retrySend();
    Q_INVOKABLE void resetSendStatus();
    Q_INVOKABLE void hidePost(const QString& postId);
    Q_INVOKABLE void retractPost(const QString& postId);
    Q_INVOKABLE void clearError();
    // Drops the cached pictures of a post that has left the board.
    void forgetPost(const QString& postId);

signals:
    void accountChanged();
    void connectingChanged();
    void accountDeleted();
    void friendsChanged();
    void blocksChanged();
    // Blocking or unblocking changes which posts are visible in both feeds.
    void relationshipsChanged();
    void invitationsChanged();
    void invitationCreated(const QString& code);
    void invitationPreviewed(bool ok, const QString& inviterName, const QString& expiresAt, const QString& code);
    void invitationAccepted(const QString& friendName);
    void receivedPage(const QVariantList& items, const QString& nextCursor);
    void sentPage(const QVariantList& items, const QString& nextCursor);
    void postDetailReady(const QString& postId, const QVariantMap& post);
    void previewReady(const QString& postId, const QString& dataUrl);
    void mediaReady(const QString& postId, const QString& contentType, const QString& dataUrl);
    void sendSucceeded(const QString& postId, bool replayed);
    void sendStatusChanged();
    void postHidden(const QString& postId);
    void postRetracted(const QString& postId);
    // The server no longer shows this post to the account.
    void postUnavailable(const QString& postId);
    void lastErrorChanged();
    void errorOccurred(const QString& operation, const QString& code, const QString& message);

private:
    struct ApiReply {
        int status = 0;
        QByteArray raw;
        QJsonObject json;
        QByteArray contentType;
        QString networkError;
    };
    using ReplyHandler = std::function<void(const ApiReply&)>;
    struct Request {
        QByteArray method;
        QString path;
        QByteArray body;
        QByteArray contentType;
        QByteArray idempotencyKey;
        ReplyHandler handler;
        // Joining and signing in carry no session token.
        bool anonymous = false;
        bool renewed = false;
    };
    struct Attachment {
        QByteArray bytes;
        QString name;
        QByteArray contentType;
        QString error;
    };

    void send(const Request& request);
    void requestJson(
        const QByteArray& method,
        const QString& path,
        const QJsonObject& body,
        const ReplyHandler& handler);
    void reportError(const QString& operation, const ApiReply& reply);
    void setError(const QString& message);
    void setSendStatus(const QString& status);
    void abortReplies();
    void clearSession();
    void clearPendingSend();
    bool beginConnecting(const QString& operation, const QString& baseUrl);
    void setConnecting(bool connecting);
    // Proves the device key to the server, then passes on the answer to the action.
    void authenticate(const QString& action, const QJsonObject& details, const ReplyHandler& handler, bool retry = true);
    void sessionStarted(const ApiReply& reply);
    void connectFailed(const QString& operation, const ApiReply& reply);
    void renewSession();
    void setJoined(bool joined);
    QVariantMap invitationMap(const QJsonObject& object) const;
    static QVariantMap mediaMap(const QJsonValue& mediaValue);
    static QString formatTime(const QString& iso);
    static void insertExpiry(QVariantMap& post, const QJsonObject& source);
    static Attachment readAttachment(const QString& path);
    static bool needsShrinking(const Attachment& attachment);
    static Attachment shrunk(Attachment attachment);
    void uploadPost(const QString& recipientId, const QString& note, const Attachment& attachment);

    std::unique_ptr<DeviceKey> key_;
    QString settingsFile_;
    QNetworkAccessManager network_;
    // Requests that met an expired session and wait for a new one.
    QList<Request> waiting_;
    bool joined_ = false;
    bool connecting_ = false;
    QSet<QNetworkReply*> replies_;
    quint64 generation_ = 0;
    QString baseUrl_;
    QByteArray token_;
    QString accountId_;
    QString displayName_;
    QVariantList friends_;
    QVariantList blocks_;
    QVariantList invitations_;
    QMap<QString, QString> previewCache_;
    QMap<QString, QString> mediaCache_;
    QString lastError_;
    QString sendStatus_ = QStringLiteral("idle");
    QString pendingKey_;
    QString pendingRecipient_;
    QString pendingNote_;
    QString pendingAttachmentPath_;
    QByteArray pendingFingerprint_;
};
