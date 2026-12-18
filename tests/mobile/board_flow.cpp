#include "ApiClient.h"
#include "BoardModel.h"
#include "InviteLink.h"
#include "fake_api_server.h"

#include <QImage>
#include <QPainter>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class BoardFlowTest : public QObject {
    Q_OBJECT

    struct Client {
        FakeApiServer server;
        QTemporaryDir folder;
        ApiClient api{folder.path()};
        BoardModel board{&api};
        BoardModel sent{&api, BoardModel::Feed::Sent};

        bool signIn()
        {
            if (!server.listen()) {
                return false;
            }
            api.join(server.url(), QStringLiteral("GOOD-CODE"), QStringLiteral("Alice"));
            return settled();
        }
        bool settled()
        {
            return QTest::qWaitFor([this]() {
                return api.signedIn() && !board.loading() && !sent.loading() && api.friends().size() == (server.friends ? 1 : 0);
            });
        }
    };

    static QStringList ids(const BoardModel& board)
    {
        QStringList result;
        for (const QVariant& post : board.posts()) {
            result.append(post.toMap().value(QStringLiteral("id")).toString());
        }
        return result;
    }

    static QString writeFile(const QTemporaryDir& directory, const QString& name, const QByteArray& bytes)
    {
        const QString path = directory.filePath(name);
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? path : QString();
    }

private slots:
    void paginationAndSignOut()
    {
        Client client;
        client.server.seed(25, 0);
        QCOMPARE(client.board.count(), 4);
        QCOMPARE(client.sent.count(), 0);
        QVERIFY(client.signIn());
        QCOMPARE(client.board.count(), 24);
        QVERIFY(client.board.hasMore());

        // Moving past the last loaded post loads the next page and opens it.
        client.board.setSelected(23);
        client.board.nextPost();
        QTRY_COMPARE(client.board.selected(), 24);
        QVERIFY(!client.board.hasMore() && !client.board.canGoNext());
        const QStringList loaded = ids(client.board);
        QCOMPARE(QSet<QString>(loaded.begin(), loaded.end()).size(), 25);
        QCOMPARE(loaded.first(), QStringLiteral("received-1"));
        QCOMPARE(loaded.last(), QStringLiteral("received-25"));
        QTRY_COMPARE(client.board.current().value(QStringLiteral("note")).toString(), QStringLiteral("Full: Note 25"));

        client.api.signOut();
        QCOMPARE(client.board.count(), 0);
        QCOMPARE(client.board.selected(), -1);
        QVERIFY(client.api.friends().isEmpty());
    }

    void retractOnlyFromSent()
    {
        Client client;
        client.server.seed(2, 2);
        QVERIFY(client.signIn());
        QCOMPARE(ids(client.sent), QStringList({QStringLiteral("sent-1"), QStringLiteral("sent-2")}));
        QCOMPARE(client.sent.posts().first().toMap().value(QStringLiteral("title")).toString(), QStringLiteral("To Bob"));

        client.board.setSelected(0);
        client.board.retractSelected();
        client.sent.setSelected(0);
        client.sent.hideSelected();
        client.sent.retractSelected();
        QTRY_COMPARE(ids(client.sent), QStringList({QStringLiteral("sent-2")}));
        QCOMPARE(client.sent.selected(), -1);
        QCOMPARE(client.board.count(), 2);
        QVERIFY(client.server.find(QStringLiteral("sent-1"))->retracted);
        QVERIFY(!client.server.requests.contains(QStringLiteral("POST /v1/posts/received-1/retract")));
        QVERIFY(!client.server.requests.contains(QStringLiteral("POST /v1/posts/sent-1/hide")));
    }

    void hideReceivedPost()
    {
        Client client;
        client.server.seed(3, 0);
        QVERIFY(client.signIn());
        client.board.setSelected(1);
        client.board.hideSelected();
        QTRY_COMPARE(ids(client.board), QStringList({QStringLiteral("received-1"), QStringLiteral("received-3")}));
    }

    void refreshShowsNewPostsAndDropsRetracted()
    {
        Client client;
        client.server.seed(3, 0);
        QVERIFY(client.signIn());
        client.server.find(QStringLiteral("received-2"))->retracted = true;
        client.server.posts.prepend({QStringLiteral("received-new"), false, QStringLiteral("New")});

        client.board.refresh();
        // The old posts stay on screen until the new page arrives.
        QCOMPARE(client.board.count(), 3);
        QTRY_COMPARE(ids(client.board), QStringList({QStringLiteral("received-new"), QStringLiteral("received-1"), QStringLiteral("received-3")}));
    }

    void refreshWhileLoadingWins()
    {
        Client client;
        client.server.seed(30, 0);
        QVERIFY(client.signIn());
        client.board.loadMore();
        client.server.posts.prepend({QStringLiteral("received-new"), false, QStringLiteral("New")});
        client.board.refresh();
        QTRY_COMPARE(ids(client.board).first(), QStringLiteral("received-new"));
        QTRY_VERIFY(!client.board.loading());
        QCOMPARE(client.board.count(), 24);
        const QStringList loaded = ids(client.board);
        QCOMPARE(QSet<QString>(loaded.begin(), loaded.end()).size(), 24);
    }

    void unchangedRefreshKeepsRows()
    {
        Client client;
        client.server.seed(3, 0, true);
        QVERIFY(client.signIn());
        QTRY_VERIFY(!client.board.posts().last().toMap().value(QStringLiteral("preview")).toString().isEmpty());
        QSignalSpy resets(client.board.grid(), &QAbstractItemModel::modelReset);
        client.board.refresh();
        QTRY_VERIFY(!client.board.loading());
        QCOMPARE(resets.size(), 0);
    }

    void failedRefreshKeepsPostsAndCanRetry()
    {
        Client client;
        client.server.seed(2, 2);
        QVERIFY(client.signIn());
        client.server.failNextListStatus = 500;
        client.board.refresh();
        QTRY_VERIFY(!client.board.errorMessage().isEmpty());
        QVERIFY(!client.board.loading());
        QCOMPARE(client.board.count(), 2);
        QVERIFY(client.sent.errorMessage().isEmpty());
        client.board.refresh();
        QTRY_VERIFY(!client.board.loading());
        QVERIFY(client.board.errorMessage().isEmpty());
    }

    void postRetractedElsewhereLeavesTheBoard()
    {
        Client client;
        client.server.seed(2, 0);
        QVERIFY(client.signIn());
        client.server.find(QStringLiteral("received-1"))->retracted = true;
        client.board.setSelected(0);
        QTRY_COMPARE(ids(client.board), QStringList({QStringLiteral("received-2")}));
        QCOMPARE(client.board.selected(), -1);
    }

    void blockAndUnblock()
    {
        Client client;
        client.server.seed(2, 1);
        QVERIFY(client.signIn());
        client.api.blockAccount(FakeApiServer::bobId());
        QTRY_COMPARE(client.api.blocks().size(), 1);
        QTRY_COMPARE(client.board.count(), 0);
        QTRY_COMPARE(client.sent.count(), 0);
        QVERIFY(client.api.friends().isEmpty());

        client.api.unblockAccount(FakeApiServer::bobId());
        QTRY_VERIFY(client.api.blocks().isEmpty());
        QTRY_COMPARE(client.board.count(), 2);
        QTRY_COMPARE(client.sent.count(), 1);
        QVERIFY(client.api.friends().isEmpty());
    }

    void sendUpdatesSentAndRetriesOnce()
    {
        Client client;
        QVERIFY(client.signIn());
        client.server.dropSendResponses = true;
        client.api.sendPost(FakeApiServer::bobId(), QStringLiteral("Hello"), QString());
        QCOMPARE(client.api.sendStatus(), QStringLiteral("pending"));
        QTRY_COMPARE(client.api.sendStatus(), QStringLiteral("failed"));
        client.server.dropSendResponses = false;
        client.api.retrySend();
        QTRY_COMPARE(client.api.sendStatus(), QStringLiteral("success"));
        QCOMPARE(QSet<QString>(client.server.sendKeys.begin(), client.server.sendKeys.end()).size(), 1);
        QTRY_COMPARE(ids(client.sent), QStringList({QStringLiteral("new-1")}));

        client.api.sendPost(FakeApiServer::bobId(), QStringLiteral("Hello"), QString());
        QTRY_COMPARE(client.sent.count(), 2);
    }

    void invalidDraftsAreNotSent_data()
    {
        QTest::addColumn<QString>("note");
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<bool>("attach");
        QTest::addColumn<bool>("accepted");
        const QByteArray png = FakeApiServer::png();
        const QString emoji = QString::fromUcs4(U"\U0001F600");
        QTest::newRow("blank") << QStringLiteral("  \n ") << QByteArray() << false << false;
        QTest::newRow("2000 code points") << emoji.repeated(2000) << QByteArray() << false << true;
        QTest::newRow("2001 code points") << emoji.repeated(2001) << QByteArray() << false << false;
        QTest::newRow("picture only") << QString() << png << true << true;
        QTest::newRow("picture with blank note") << QStringLiteral(" ") << png << true << true;
        QTest::newRow("empty file") << QStringLiteral("Hi") << QByteArray() << true << false;
        QTest::newRow("text file") << QStringLiteral("Hi") << QByteArray("not a picture") << true << false;
        QTest::newRow("10 MiB") << QString() << png + QByteArray(10485760 - png.size(), '\0') << true << true;
        QTest::newRow("over 10 MiB") << QString() << png + QByteArray(10485761 - png.size(), '\0') << true << false;
    }

    void invalidDraftsAreNotSent()
    {
        QFETCH(QString, note);
        QFETCH(QByteArray, bytes);
        QFETCH(bool, attach);
        QFETCH(bool, accepted);
        QTemporaryDir directory;
        // The wrong extension and the space check that content and file URLs are handled.
        const QString path = attach ? QUrl::fromLocalFile(writeFile(directory, QStringLiteral("my file.txt"), bytes)).toString() : QString();

        Client client;
        QVERIFY(client.signIn());
        client.api.sendPost(FakeApiServer::bobId(), note, path);
        QTRY_COMPARE(client.api.sendStatus(), accepted ? QStringLiteral("success") : QStringLiteral("invalid"));
        QCOMPARE(client.server.posts.size(), accepted ? 1 : 0);
        QCOMPARE(client.api.lastError().isEmpty(), accepted);
    }

    void expiredPostsLeaveTheBoard()
    {
        Client client;
        client.server.seed(3, 1, true);
        const QDateTime soon = QDateTime::currentDateTimeUtc().addSecs(3);
        client.server.find(QStringLiteral("received-3"))->expiresAt = soon;
        client.server.find(QStringLiteral("sent-1"))->expiresAt = soon;
        QVERIFY(client.signIn());
        QCOMPARE(client.board.count(), 3);
        QVERIFY(client.board.posts().first().toMap().value(QStringLiteral("expires")).toString().contains(QStringLiteral(" at ")));

        // It goes even while it is being read, and without asking the server.
        client.board.setSelected(2);
        QTRY_VERIFY(!client.board.current().value(QStringLiteral("image")).toString().isEmpty());
        const qsizetype requests = client.server.requests.size();
        QTRY_COMPARE_WITH_TIMEOUT(ids(client.board), QStringList({QStringLiteral("received-1"), QStringLiteral("received-2")}), 6000);
        QTRY_COMPARE(client.sent.count(), 0);
        QCOMPARE(client.board.selected(), -1);
        QCOMPARE(client.server.requests.size(), requests);

        // The cached picture is gone too, so asking again reaches the server.
        client.api.fetchMedia(QStringLiteral("received-3"));
        QTRY_VERIFY(client.server.requests.size() > requests);
    }

    void largePhotosShrinkBeforeUpload()
    {
        QTemporaryDir directory;
        const auto picture = [&](const QString& name, const QSize& size) {
            QImage image(size, QImage::Format_RGB32);
            QPainter painter(&image);
            for (int x = 0; x < size.width(); x += 8) {
                painter.fillRect(x, 0, 8, size.height(), QColor::fromHsv(x % 360, 200, 200));
            }
            painter.end();
            const QString path = directory.filePath(name);
            return image.save(path) ? path : QString();
        };
        Client client;
        QVERIFY(client.signIn());
        const auto send = [&](const QString& path) {
            client.api.resetSendStatus();
            client.api.sendPost(FakeApiServer::bobId(), QString(), path);
            return QTest::qWaitFor([&]() { return client.api.sendStatus() == QStringLiteral("success"); }, 10000);
        };

        QVERIFY(send(picture(QStringLiteral("photo.jpg"), QSize(4000, 3000))));
        QVERIFY(client.server.lastAttachment.startsWith("\xFF\xD8"));
        QCOMPARE(QImage::fromData(client.server.lastAttachment).size(), QSize(2048, 1536));
        QVERIFY(send(picture(QStringLiteral("screen.png"), QSize(1000, 3000))));
        QCOMPARE(QImage::fromData(client.server.lastAttachment, "PNG").height(), 2048);

        // Pictures that already fit are sent untouched.
        const QString small = picture(QStringLiteral("small.jpg"), QSize(800, 600));
        QVERIFY(send(small));
        QFile original(small);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(client.server.lastAttachment, original.readAll());

        // Signing out while a photo is being prepared cancels the send.
        const qsizetype posts = client.server.posts.size();
        client.api.sendPost(FakeApiServer::bobId(), QString(), directory.filePath(QStringLiteral("photo.jpg")));
        QCOMPARE(client.api.sendStatus(), QStringLiteral("pending"));
        client.api.signOut();
        QTest::qWait(1500);
        QCOMPARE(client.server.posts.size(), posts);
        QCOMPARE(client.api.sendStatus(), QStringLiteral("idle"));
    }

    void retryAfterShrinkingNeverSendsTwice()
    {
        QTemporaryDir directory;
        QImage image(3000, 2000, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        const QString path = directory.filePath(QStringLiteral("photo.jpg"));
        QVERIFY(image.save(path));
        Client client;
        QVERIFY(client.signIn());
        client.server.dropSendResponses = true;
        client.api.sendPost(FakeApiServer::bobId(), QString(), path);
        QTRY_COMPARE_WITH_TIMEOUT(client.api.sendStatus(), QStringLiteral("failed"), 10000);
        const QByteArray first = client.server.lastAttachment;
        client.server.dropSendResponses = false;
        client.api.retrySend();
        QTRY_COMPARE_WITH_TIMEOUT(client.api.sendStatus(), QStringLiteral("success"), 10000);
        QCOMPARE(client.server.lastAttachment, first);
        QCOMPARE(client.server.posts.size(), 1);
    }

    void joinSavesTheLogin()
    {
        Client client;
        QVERIFY(client.server.listen());
        client.api.join(QStringLiteral("board.example"), QStringLiteral("GOOD-CODE"), QStringLiteral("Alice"));
        QVERIFY(client.api.lastError().contains(QStringLiteral("server URL")));
        client.api.join(client.server.url() + QLatin1Char('/'), QStringLiteral("BAD"), QStringLiteral("Alice"));
        QVERIFY(client.api.connecting());
        QTRY_VERIFY(client.api.lastError().contains(QStringLiteral("no longer available")));
        QVERIFY(!client.api.joined() && !client.api.signedIn() && !client.api.connecting());

        // A challenge that was used up on the way is replaced without bothering anyone.
        client.server.failNextLogins = 1;
        client.api.join(client.server.url(), QStringLiteral(" GOOD-CODE "), QStringLiteral(" Alice "));
        QVERIFY(client.settled());
        QVERIFY(client.api.joined());
        QCOMPARE(client.api.displayName(), QStringLiteral("Alice"));
        QCOMPARE(client.server.lastLogin.value(QStringLiteral("displayName")).toString(), QStringLiteral("Alice"));
        const QJsonValue key = client.server.lastLogin.value(QStringLiteral("publicKey"));
        QVERIFY(!key.toString().isEmpty());

        // Only this user can read the key, and the session token is never written down.
        const QFileInfo keyFile(client.folder.filePath(QStringLiteral("device.key")));
        QCOMPARE(keyFile.permissions() & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther), QFile::Permissions());
        for (const QFileInfo& info : QDir(client.folder.path()).entryInfoList(QDir::Files)) {
            QFile file(info.filePath());
            QVERIFY(file.open(QIODevice::ReadOnly) && !file.readAll().contains("token-"));
        }

        // The next launch signs in with the same key and no code.
        ApiClient relaunched(client.folder.path());
        QVERIFY(relaunched.joined());
        relaunched.start();
        QTRY_VERIFY(relaunched.signedIn());
        QCOMPARE(client.server.lastLogin.value(QStringLiteral("publicKey")), key);
        QVERIFY(!client.server.lastLogin.contains(QStringLiteral("inviteCode")));

        // After signing out, a launch waits to be asked.
        relaunched.signOut();
        QTRY_VERIFY(client.server.requests.contains(QStringLiteral("POST /v1/auth/sign-out")));
        ApiClient signedOut(client.folder.path());
        signedOut.start();
        QVERIFY(signedOut.joined() && !signedOut.connecting());
        signedOut.signIn(signedOut.baseUrl());
        QTRY_VERIFY(signedOut.signedIn());
        ApiClient again(client.folder.path());
        again.start();
        QVERIFY(again.connecting());
    }

    void expiredSessionRenewsItself()
    {
        Client client;
        client.server.seed(2, 2);
        QVERIFY(client.signIn());
        client.server.expireSession();
        client.server.requests.clear();
        client.board.refresh();
        client.sent.refresh();
        client.api.sendPost(FakeApiServer::bobId(), QStringLiteral("Kept"), QString());
        QTRY_COMPARE(client.api.sendStatus(), QStringLiteral("success"));
        QVERIFY(client.settled());
        QVERIFY(client.api.signedIn() && client.api.lastError().isEmpty());
        QCOMPARE(client.board.count(), 2);
        QTRY_COMPARE(client.sent.count(), 3);
        // Several requests met the expired session together, and one sign-in served them all.
        QCOMPARE(client.server.requests.count(QStringLiteral("POST /v1/auth/sign-in")), 1);

        // A server that is briefly unwell doesn't sign anyone out.
        client.server.expireSession();
        client.server.failNextChallengeStatus = 500;
        client.board.refresh();
        QTRY_VERIFY(!client.board.loading());
        QVERIFY(client.api.signedIn() && !client.api.lastError().isEmpty());
        QCOMPARE(client.board.count(), 2);
        client.board.refresh();
        QVERIFY(client.settled());
        QVERIFY(client.api.signedIn());
    }

    void forgottenDeviceSignsOut()
    {
        Client client;
        client.server.seed(2, 0);
        QVERIFY(client.signIn());
        client.server.expireSession();
        client.server.joined = false;
        client.board.refresh();
        QTRY_VERIFY(!client.api.signedIn());
        QCOMPARE(client.board.count(), 0);
        QVERIFY(!client.api.joined() && !client.api.connecting());
        QVERIFY(client.api.lastError().contains(QStringLiteral("no longer has an account")));
        QVERIFY(!ApiClient(client.folder.path()).joined());
    }

    void inviteLinks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("server");
        QTest::addColumn<QString>("code");
        QTest::newRow("link") << "https://board.test/join#CB-1" << "https://board.test" << "CB-1";
        QTest::newRow("inside a message") << "Join me: https://Board.test/join#CB-1. See you!" << "https://board.test" << "CB-1";
        QTest::newRow("own port") << "http://10.0.0.2:8080/join#CB-1" << "http://10.0.0.2:8080" << "CB-1";
        QTest::newRow("code") << "  CB-1 " << "" << "CB-1";
        QTest::newRow("another page") << "https://board.test/about#CB-1" << "" << "https://board.test/about#CB-1";
        QTest::newRow("nothing") << "" << "" << "";
    }

    void inviteLinks()
    {
        QFETCH(QString, text);
        const InviteLink invite = InviteLink::read(text);
        QTEST(invite.server, "server");
        QTEST(invite.code, "code");
    }

    void serverAddress()
    {
        QCOMPARE(ApiClient::normalizedUrl(QStringLiteral(" HTTPS://Board.Test:443/ ")), QStringLiteral("https://board.test"));
        QCOMPARE(ApiClient::normalizedUrl(QStringLiteral("http://127.0.0.1:8080/")), QStringLiteral("http://127.0.0.1:8080"));
        QVERIFY(ApiClient::normalizedUrl(QStringLiteral("board.test")).isEmpty());
        QVERIFY(ApiClient::normalizedUrl(QStringLiteral("ftp://board.test")).isEmpty());
    }

    void deleteAccountClearsEverything()
    {
        Client client;
        client.server.seed(2, 2);
        QVERIFY(client.signIn());
        QSignalSpy deleted(&client.api, &ApiClient::accountDeleted);
        client.api.deleteAccount();
        QTRY_COMPARE(deleted.size(), 1);
        QVERIFY(client.server.accountDeleted && !client.api.signedIn() && !client.api.joined());
        QVERIFY(!QFile::exists(client.folder.filePath(QStringLiteral("device.key"))));
        QCOMPARE(client.board.count() + client.sent.count(), 0);
    }
};

QTEST_GUILESS_MAIN(BoardFlowTest)
#include "board_flow.moc"
