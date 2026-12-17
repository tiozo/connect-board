#include "ApiClient.h"
#include "BoardModel.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QtTest/QtTest>

class FakeApiServer : public QObject {
    Q_OBJECT
public:
    explicit FakeApiServer(QObject* parent = nullptr)
        : QObject(parent)
    {
        connect(&server_, &QTcpServer::newConnection, this, &FakeApiServer::acceptConnections);
    }

    bool listen()
    {
        return server_.listen(QHostAddress::LocalHost, 0);
    }

    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort());
    }

private slots:
    void acceptConnections()
    {
        while (QTcpSocket* socket = server_.nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { handle(socket); });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    }

private:
    void send(QTcpSocket* socket, int status, const QByteArray& body, const QByteArray& contentType = QByteArrayLiteral("application/json"))
    {
        QByteArray reason = status == 200 ? QByteArrayLiteral("OK")
            : status == 204 ? QByteArrayLiteral("No Content")
            : status == 201 ? QByteArrayLiteral("Created")
            : QByteArrayLiteral("Not Found");
        QByteArray response = QByteArrayLiteral("HTTP/1.1 ") + QByteArray::number(status) + ' ' + reason + QByteArrayLiteral("\r\n");
        if (status != 204) {
            response += QByteArrayLiteral("Content-Type: ") + contentType + QByteArrayLiteral("\r\n");
        }
        response += QByteArrayLiteral("Content-Length: ") + QByteArray::number(body.size()) + QByteArrayLiteral("\r\n");
        response += QByteArrayLiteral("Connection: close\r\n\r\n");
        response += body;
        socket->write(response);
        socket->disconnectFromHost();
    }

    void handle(QTcpSocket* socket)
    {
        QByteArray& buffer = buffers_[socket];
        buffer += socket->readAll();
        const int headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        if (lines.isEmpty()) {
            return;
        }
        const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
        if (requestLine.size() < 2) {
            return;
        }
        const QByteArray method = requestLine.at(0);
        const QString target = QString::fromUtf8(requestLine.at(1));
        const QUrl url(target);
        const QString path = url.path();

        if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/me")) {
            QJsonObject account;
            account.insert(QStringLiteral("id"), QStringLiteral("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
            account.insert(QStringLiteral("email"), QStringLiteral("alice@example.com"));
            account.insert(QStringLiteral("displayName"), QStringLiteral("Alice"));
            account.insert(QStringLiteral("createdAt"), QStringLiteral("2026-12-17T03:00:00Z"));
            send(socket, 200, QJsonDocument(account).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/friends")) {
            QJsonObject response;
            response.insert(QStringLiteral("items"), QJsonArray());
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/invitations")) {
            QJsonObject response;
            response.insert(QStringLiteral("items"), QJsonArray());
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/posts/received")) {
            QStringList ids;
            for (int index = 1; index <= 25; ++index) {
                const QString id = QStringLiteral("post-%1").arg(index);
                if (!retracted_.contains(id)) {
                    ids.append(id);
                }
            }
            const QString cursor = url.query(QUrl::FullyDecoded);
            const int start = cursor.contains(QStringLiteral("cursor=cursor-2")) ? 24 : 0;
            QJsonArray items;
            for (int index = start; index < ids.size() && index < start + 24; ++index) {
                const QString id = ids.at(index);
                QJsonObject sender;
                sender.insert(QStringLiteral("id"), QStringLiteral("bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb"));
                sender.insert(QStringLiteral("displayName"), QStringLiteral("Sender"));
                QJsonObject item;
                item.insert(QStringLiteral("id"), id);
                item.insert(QStringLiteral("sender"), sender);
                item.insert(QStringLiteral("createdAt"), QStringLiteral("2026-12-17T03:30:00Z"));
                item.insert(QStringLiteral("notePreview"), QStringLiteral("Preview ") + id);
                item.insert(QStringLiteral("media"), QJsonValue::Null);
                items.append(item);
            }
            QJsonObject response;
            response.insert(QStringLiteral("items"), items);
            response.insert(QStringLiteral("nextCursor"), (start + 24 < ids.size()) ? QJsonValue(QStringLiteral("cursor-2")) : QJsonValue(QJsonValue::Null));
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("POST") && path.startsWith(QStringLiteral("/v1/posts/")) && path.endsWith(QStringLiteral("/retract"))) {
            const QString id = path.mid(QStringLiteral("/v1/posts/").size(), path.size() - QStringLiteral("/v1/posts/").size() - QStringLiteral("/retract").size());
            retracted_.insert(id);
            send(socket, 204, QByteArray());
        } else if (method == QByteArrayLiteral("GET") && path.startsWith(QStringLiteral("/v1/posts/"))) {
            const QString id = path.mid(QStringLiteral("/v1/posts/").size());
            if (retracted_.contains(id)) {
                send(socket, 404, QByteArrayLiteral("{\"code\":\"post_not_found\",\"message\":\"Post not found.\"}"));
                return;
            }
            QJsonObject sender;
            sender.insert(QStringLiteral("id"), QStringLiteral("bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb"));
            sender.insert(QStringLiteral("displayName"), QStringLiteral("Sender"));
            QJsonObject recipient;
            recipient.insert(QStringLiteral("id"), QStringLiteral("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
            recipient.insert(QStringLiteral("displayName"), QStringLiteral("Alice"));
            QJsonObject post;
            post.insert(QStringLiteral("id"), id);
            post.insert(QStringLiteral("sender"), sender);
            post.insert(QStringLiteral("recipient"), recipient);
            post.insert(QStringLiteral("note"), QStringLiteral("Full note ") + id);
            post.insert(QStringLiteral("createdAt"), QStringLiteral("2026-12-17T03:30:00Z"));
            post.insert(QStringLiteral("media"), QJsonValue::Null);
            send(socket, 200, QJsonDocument(post).toJson(QJsonDocument::Compact));
        } else {
            send(socket, 404, QByteArrayLiteral("{\"code\":\"post_not_found\",\"message\":\"Post not found.\"}"));
        }
        buffers_.remove(socket);
    }

    QTcpServer server_;
    QMap<QTcpSocket*, QByteArray> buffers_;
    QSet<QString> retracted_;
};

class BoardFlowTest : public QObject {
    Q_OBJECT

private slots:
    void paginationRetractionAndSignOut()
    {
        FakeApiServer server;
        QVERIFY(server.listen());

        ApiClient api;
        BoardModel board(&api);
        QCOMPARE(board.posts().size(), 4);

        api.signIn(server.url(), QStringLiteral("test-token"));
        QTRY_VERIFY(api.signedIn());
        QTRY_COMPARE(board.posts().size(), 24);
        QVERIFY(board.hasMore());

        board.loadMore();
        QTRY_COMPARE(board.posts().size(), 25);
        QVERIFY(!board.hasMore());

        QSet<QString> ids;
        for (int index = 0; index < board.posts().size(); ++index) {
            ids.insert(board.posts().at(index).toMap().value(QStringLiteral("id")).toString());
        }
        QCOMPARE(ids.size(), 25);
        QCOMPARE(board.posts().at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("post-1"));
        QCOMPARE(board.posts().at(24).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("post-25"));

        board.setSelected(0);
        QTRY_COMPARE(board.posts().at(0).toMap().value(QStringLiteral("note")).toString(), QStringLiteral("Full note post-1"));

        board.retractSelected();
        QTRY_COMPARE(board.posts().size(), 24);
        QCOMPARE(board.selected(), -1);
        for (const QVariant& post : board.posts()) {
            QVERIFY(post.toMap().value(QStringLiteral("id")).toString() != QStringLiteral("post-1"));
        }

        board.refresh();
        QVERIFY(board.loading());
        QTRY_VERIFY(!board.loading());
        QCOMPARE(board.posts().size(), 24);
        QVERIFY(!board.hasMore());
        for (const QVariant& post : board.posts()) {
            QVERIFY(post.toMap().value(QStringLiteral("id")).toString() != QStringLiteral("post-1"));
        }

        board.signOut();
        QTRY_VERIFY(!api.signedIn());
        QCOMPARE(board.posts().size(), 0);
        QCOMPARE(board.selected(), -1);
    }
};

QTEST_GUILESS_MAIN(BoardFlowTest)
#include "board_flow.moc"
