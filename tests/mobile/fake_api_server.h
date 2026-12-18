#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

// In-memory stand-in for the API, seen by one caller (Alice). It applies the same
// sender/recipient rules as the real server so a client bug cannot pass unnoticed.
class FakeApiServer : public QObject {
public:
    struct Post {
        QString id;
        bool sentByAlice = false;
        QString note;
        bool picture = false;
        bool hidden = false;
        bool retracted = false;
        QDateTime expiresAt = QDateTime::currentDateTimeUtc().addDays(1);
    };

    static QString bobId() { return QStringLiteral("bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb"); }
    static QByteArray png()
    {
        return QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==");
    }

    // Newest first.
    QList<Post> posts;
    bool friends = true;
    bool blocked = false;
    // Whether the device that asks has an account. Joining sets it.
    bool joined = false;
    bool accountDeleted = false;
    // Answers this many joins or sign-ins as if the challenge had been used already.
    int failNextLogins = 0;
    int failNextChallengeStatus = 0;
    QJsonObject lastLogin;
    // Publishes posts but closes the connection instead of answering. Qt resends a dropped
    // request by itself, so this stays on until the test turns it off.
    bool dropSendResponses = false;
    int failNextListStatus = 0;
    QStringList requests;
    QStringList sendKeys;
    QByteArray lastAttachment;

    FakeApiServer()
    {
        connect(&server_, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { read(socket); });
                connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
                    buffers_.remove(socket);
                    socket->deleteLater();
                });
            }
        });
    }

    bool listen() { return server_.listen(QHostAddress::LocalHost, 0); }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort()); }

    void seed(int received, int sent, bool pictures = false)
    {
        for (int index = 1; index <= received; ++index) {
            posts.append({QStringLiteral("received-%1").arg(index), false, QStringLiteral("Note %1").arg(index), pictures});
        }
        for (int index = 1; index <= sent; ++index) {
            posts.append({QStringLiteral("sent-%1").arg(index), true, QStringLiteral("My note %1").arg(index), pictures});
        }
    }

    // The next request with the old token gets 401, as after 12 hours.
    void expireSession() { token_.clear(); }

    Post* find(const QString& id)
    {
        for (Post& post : posts) {
            if (post.id == id) {
                return &post;
            }
        }
        return nullptr;
    }

private:
    static QJsonObject account(bool alice)
    {
        return {{QStringLiteral("id"), alice ? QStringLiteral("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa") : bobId()},
                {QStringLiteral("displayName"), alice ? QStringLiteral("Alice") : QStringLiteral("Bob")}};
    }

    static QJsonValue media(const Post& post)
    {
        if (!post.picture) {
            return QJsonValue::Null;
        }
        return QJsonObject{{QStringLiteral("kind"), QStringLiteral("png")},
                           {QStringLiteral("contentType"), QStringLiteral("image/png")},
                           {QStringLiteral("sizeBytes"), png().size()},
                           {QStringLiteral("width"), 1},
                           {QStringLiteral("height"), 1},
                           {QStringLiteral("frameCount"), 1}};
    }

    bool visible(const Post& post) const
    {
        return !blocked && !post.retracted && (post.sentByAlice || !post.hidden);
    }

    static void send(QTcpSocket* socket, int status, const QByteArray& body = {}, const QByteArray& type = "application/json")
    {
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Status\r\nContent-Type: " + type
            + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }
    static void send(QTcpSocket* socket, int status, const QJsonObject& body)
    {
        send(socket, status, QJsonDocument(body).toJson(QJsonDocument::Compact));
    }
    static void fail(QTcpSocket* socket, int status, const QString& code, const QString& message)
    {
        send(socket, status, QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}});
    }
    static void notFound(QTcpSocket* socket)
    {
        fail(socket, 404, QStringLiteral("post_not_found"), QStringLiteral("Post not found."));
    }

    void read(QTcpSocket* socket)
    {
        QByteArray& buffer = buffers_[socket];
        buffer += socket->readAll();
        const int headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        QHash<QByteArray, QByteArray> headers;
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        for (int index = 1; index < lines.size(); ++index) {
            const int colon = lines.at(index).indexOf(':');
            headers.insert(lines.at(index).left(colon).trimmed().toLower(), lines.at(index).mid(colon + 1).trimmed());
        }
        if (buffer.size() < headerEnd + 4 + headers.value("content-length").toInt()) {
            return;
        }
        const QByteArray body = buffer.mid(headerEnd + 4);
        const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
        buffer.clear();
        handle(socket, QString::fromLatin1(requestLine.value(0)), QUrl(QString::fromLatin1(requestLine.value(1))), headers, body);
    }

    void handle(QTcpSocket* socket, const QString& method, const QUrl& url, const QHash<QByteArray, QByteArray>& headers, const QByteArray& body)
    {
        const QString path = url.path();
        const QString request = method + QLatin1Char(' ') + path;
        requests.append(request);

        if (path.startsWith(QStringLiteral("/v1/auth/")) && path != QStringLiteral("/v1/auth/sign-out")) {
            login(socket, path.section(QLatin1Char('/'), 3), QJsonDocument::fromJson(body).object());
        } else if (token_.isEmpty() || headers.value("authorization") != "Bearer " + token_) {
            fail(socket, 401, QStringLiteral("unauthorized"), QStringLiteral("Valid authentication is required."));
        } else if (request == QStringLiteral("POST /v1/auth/sign-out")) {
            token_.clear();
            send(socket, 204);
        } else if (request == QStringLiteral("DELETE /v1/me")) {
            accountDeleted = true;
            joined = false;
            token_.clear();
            send(socket, 204);
        } else if (request == QStringLiteral("GET /v1/friends")) {
            QJsonArray items;
            if (friends) {
                items.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("friendship")}, {QStringLiteral("friend"), account(false)}});
            }
            send(socket, 200, QJsonObject{{QStringLiteral("items"), items}});
        } else if (request == QStringLiteral("GET /v1/blocks")) {
            QJsonArray items;
            if (blocked) {
                items.append(QJsonObject{{QStringLiteral("account"), account(false)}});
            }
            send(socket, 200, QJsonObject{{QStringLiteral("items"), items}});
        } else if (request == QStringLiteral("POST /v1/blocks")) {
            blocked = true;
            friends = false;
            send(socket, 204);
        } else if (request == QStringLiteral("DELETE /v1/blocks/") + bobId()) {
            blocked = false;
            send(socket, 204);
        } else if (request == QStringLiteral("POST /v1/invitations")) {
            send(socket, 201, QJsonObject{{QStringLiteral("id"), QStringLiteral("invite")}, {QStringLiteral("code"), QStringLiteral("CB-NEW")}, {QStringLiteral("expiresAt"), QStringLiteral("2030-01-01T00:00:00Z")}});
        } else if (request == QStringLiteral("GET /v1/invitations")) {
            send(socket, 200, QJsonObject{{QStringLiteral("items"), QJsonArray()}});
        } else if (request == QStringLiteral("POST /v1/invitations/preview")) {
            if (body.contains("GOOD-CODE")) {
                send(socket, 200, QJsonObject{{QStringLiteral("inviter"), account(false)}, {QStringLiteral("expiresAt"), QStringLiteral("2030-01-01T00:00:00Z")}});
            } else {
                fail(socket, 410, QStringLiteral("invitation_unavailable"), QStringLiteral("This invitation is no longer available."));
            }
        } else if (request == QStringLiteral("GET /v1/posts/received") || request == QStringLiteral("GET /v1/posts/sent")) {
            list(socket, path.endsWith(QStringLiteral("/sent")), QUrlQuery(url).queryItemValue(QStringLiteral("cursor")));
        } else if (request == QStringLiteral("POST /v1/posts")) {
            publish(socket, QString::fromLatin1(headers.value("idempotency-key")), body);
        } else if (path.startsWith(QStringLiteral("/v1/posts/"))) {
            const QStringList parts = path.split(QLatin1Char('/'));
            postAction(socket, parts.value(3), parts.value(4));
        } else {
            fail(socket, 404, QStringLiteral("not_found"), QStringLiteral("Unexpected request."));
        }
    }

    void login(QTcpSocket* socket, const QString& action, const QJsonObject& body)
    {
        if (action == QStringLiteral("challenges")) {
            if (failNextChallengeStatus != 0) {
                fail(socket, std::exchange(failNextChallengeStatus, 0), QStringLiteral("internal_error"), QStringLiteral("Internal server error."));
                return;
            }
            send(socket, 201, QJsonObject{{QStringLiteral("id"), QStringLiteral("cccccccc-cccc-4ccc-8ccc-cccccccccccc")}, {QStringLiteral("nonce"), QStringLiteral("bm9uY2U")}});
            return;
        }
        lastLogin = body;
        if (failNextLogins > 0) {
            --failNextLogins;
            fail(socket, 401, QStringLiteral("login_failed"), QStringLiteral("This device could not prove its identity. Try again."));
            return;
        }
        if (action == QStringLiteral("join") && !joined) {
            if (body.value(QStringLiteral("inviteCode")) != QStringLiteral("GOOD-CODE")) {
                fail(socket, 410, QStringLiteral("invitation_unavailable"), QStringLiteral("This invitation is no longer available."));
                return;
            }
            joined = true;
        }
        if (!joined) {
            fail(socket, 401, QStringLiteral("not_joined"), QStringLiteral("This device has no account here."));
            return;
        }
        token_ = "token-" + QByteArray::number(++logins_);
        send(socket, 200, QJsonObject{{QStringLiteral("token"), QString::fromLatin1(token_)}, {QStringLiteral("account"), account(true)}});
    }

    void list(QTcpSocket* socket, bool sent, const QString& cursor)
    {
        if (failNextListStatus != 0) {
            const int status = failNextListStatus;
            failNextListStatus = 0;
            fail(socket, status, QStringLiteral("internal_error"), QStringLiteral("Internal server error."));
            return;
        }
        QJsonArray items;
        QString next;
        bool started = cursor.isEmpty();
        for (const Post& post : posts) {
            if (post.sentByAlice != sent) {
                continue;
            }
            if (started && visible(post)) {
                if (items.size() == 24) {
                    next = items.last().toObject().value(QStringLiteral("id")).toString();
                    break;
                }
                items.append(QJsonObject{
                    {QStringLiteral("id"), post.id},
                    {sent ? QStringLiteral("recipient") : QStringLiteral("sender"), account(false)},
                    {QStringLiteral("createdAt"), QStringLiteral("2026-12-17T03:30:00Z")},
                    {QStringLiteral("expiresAt"), post.expiresAt.toString(Qt::ISODate)},
                    {QStringLiteral("notePreview"), QString(QStringLiteral("Preview: ") + post.note)},
                    {QStringLiteral("media"), media(post)}});
            }
            started = started || post.id == cursor;
        }
        send(socket, 200, QJsonObject{
            {QStringLiteral("items"), items},
            {QStringLiteral("nextCursor"), next.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(next)}});
    }

    void publish(QTcpSocket* socket, const QString& key, const QByteArray& body)
    {
        sendKeys.append(key);
        const qsizetype attachment = body.indexOf("name=\"attachment\"");
        if (attachment >= 0) {
            const qsizetype start = body.indexOf("\r\n\r\n", attachment) + 4;
            lastAttachment = body.mid(start, body.lastIndexOf("\r\n--", body.size() - 5) - start);
        }
        const bool replay = published_.contains(key);
        if (!replay) {
            if (!friends) {
                fail(socket, 403, QStringLiteral("friendship_required"), QStringLiteral("A current mutual friendship is required to send."));
                return;
            }
            const QString id = QStringLiteral("new-%1").arg(published_.size() + 1);
            published_.insert(key, id);
            posts.prepend({id, true, QStringLiteral("Just sent"), body.contains("name=\"attachment\"")});
        }
        if (dropSendResponses) {
            socket->abort();
            return;
        }
        send(socket, replay ? 200 : 201, QJsonObject{{QStringLiteral("id"), published_.value(key)}});
    }

    void postAction(QTcpSocket* socket, const QString& id, const QString& action)
    {
        Post* post = find(id);
        const bool wrongRole = post && ((action == QStringLiteral("hide") && post->sentByAlice)
            || (action == QStringLiteral("retract") && !post->sentByAlice));
        if (!post || wrongRole || !visible(*post)) {
            notFound(socket);
        } else if (action == QStringLiteral("hide")) {
            post->hidden = true;
            send(socket, 204);
        } else if (action == QStringLiteral("retract")) {
            post->retracted = true;
            send(socket, 204);
        } else if (!action.isEmpty()) {
            send(socket, 200, png(), "image/png");
        } else {
            send(socket, 200, QJsonObject{
                {QStringLiteral("id"), post->id},
                {QStringLiteral("sender"), account(post->sentByAlice)},
                {QStringLiteral("recipient"), account(!post->sentByAlice)},
                {QStringLiteral("note"), QString(QStringLiteral("Full: ") + post->note)},
                {QStringLiteral("createdAt"), QStringLiteral("2026-12-17T03:30:00Z")},
                {QStringLiteral("expiresAt"), post->expiresAt.toString(Qt::ISODate)},
                {QStringLiteral("media"), media(*post)}});
        }
    }

    QTcpServer server_;
    QByteArray token_;
    int logins_ = 0;
    QHash<QTcpSocket*, QByteArray> buffers_;
    QHash<QString, QString> published_;
};
