#include "ApiClient.h"
#include "BoardModel.h"
#include "fake_api_server.h"

#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class BoardFlowTest : public QObject {
    Q_OBJECT

    struct Client {
        FakeApiServer server;
        ApiClient api;
        BoardModel board{&api};
        BoardModel sent{&api, BoardModel::Feed::Sent};

        bool signIn()
        {
            if (!server.listen()) {
                return false;
            }
            api.signIn(server.url(), QStringLiteral("test-token"));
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

    void expiredSessionSignsOut()
    {
        Client client;
        client.server.seed(2, 0);
        QVERIFY(client.signIn());
        client.server.tokenExpired = true;
        client.board.refresh();
        QTRY_VERIFY(!client.api.signedIn());
        QCOMPARE(client.board.count(), 0);
        QVERIFY(client.api.lastError().contains(QStringLiteral("expired")));
    }

    void deleteAccountClearsEverything()
    {
        Client client;
        client.server.seed(2, 2);
        QVERIFY(client.signIn());
        QSignalSpy deleted(&client.api, &ApiClient::accountDeleted);
        client.api.deleteAccount();
        QTRY_COMPARE(deleted.size(), 1);
        QVERIFY(client.server.accountDeleted && !client.api.signedIn());
        QCOMPARE(client.board.count() + client.sent.count(), 0);
    }
};

QTEST_GUILESS_MAIN(BoardFlowTest)
#include "board_flow.moc"
