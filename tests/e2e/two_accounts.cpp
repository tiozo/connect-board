#include "ApiClient.h"
#include "BoardModel.h"
#include "InviteLink.h"

#include <QColor>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

// Runs the app's own client code for two accounts against the real server.
// tests/e2e/run.sh provides the server and the CB_E2E_* variables.
class TwoAccountsTest : public QObject {
    Q_OBJECT

    struct Person {
        QTemporaryDir folder;
        ApiClient api{folder.path()};
        BoardModel board{&api};
        BoardModel sent{&api, BoardModel::Feed::Sent};

        bool join(const QString& code, const QString& nickname)
        {
            // Server invites arrive as a link, like a friend would receive.
            const InviteLink invite = InviteLink::read(code);
            api.join(invite.server.isEmpty() ? qEnvironmentVariable("CB_E2E_URL") : invite.server, invite.code, nickname);
            return QTest::qWaitFor([this]() { return api.signedIn() && settled(); }, 10000);
        }
        bool settled() const { return !board.loading() && !sent.loading(); }
        bool refresh()
        {
            board.refresh();
            sent.refresh();
            return QTest::qWaitFor([this]() { return settled(); }, 10000);
        }
        bool send(const Person& to, const QString& note, const QString& path = QString())
        {
            const int before = sent.count();
            api.sendPost(to.api.accountId(), note, path);
            return QTest::qWaitFor([this, before]() {
                return api.sendStatus() != QStringLiteral("pending") && (api.sendStatus() != QStringLiteral("success") || sent.count() == before + 1);
            }, 15000) && api.sendStatus() == QStringLiteral("success");
        }
    };

    Person alice;
    Person bob;
    QTemporaryDir files;

    static QString field(const BoardModel& board, int row, const char* name)
    {
        return board.posts().value(row).toMap().value(QString::fromLatin1(name)).toString();
    }

    bool connectFriends()
    {
        QSignalSpy created(&alice.api, &ApiClient::invitationCreated);
        alice.api.createInvitation();
        if (!QTest::qWaitFor([&]() { return created.size() == 1; })) {
            return false;
        }
        const QString code = created.first().first().toString();
        QSignalSpy previewed(&bob.api, &ApiClient::invitationPreviewed);
        bob.api.previewInvitation(code);
        if (!QTest::qWaitFor([&]() { return previewed.size() == 1; })
            || !previewed.first().at(0).toBool() || previewed.first().at(1).toString() != alice.api.displayName()) {
            return false;
        }
        bob.api.acceptInvitation(code);
        if (!QTest::qWaitFor([&]() { return bob.api.friends().size() == 1; })) {
            return false;
        }
        alice.api.loadFriends();
        return QTest::qWaitFor([&]() { return alice.api.friends().size() == 1; });
    }

private slots:
    void joinWithServerCode()
    {
        QVERIFY(files.isValid());
        QVERIFY(qEnvironmentVariable("CB_E2E_CODE").startsWith(qEnvironmentVariable("CB_E2E_URL") + QStringLiteral("/join#")));
        QVERIFY2(alice.join(qEnvironmentVariable("CB_E2E_CODE"), QStringLiteral("Alice")), qPrintable(alice.api.lastError()));
        QCOMPARE(alice.api.displayName(), QStringLiteral("Alice"));
        QCOMPARE(alice.board.count(), 0);
        QVERIFY(!bob.join(qEnvironmentVariable("CB_E2E_CODE"), QStringLiteral("Bob")));
        QVERIFY(bob.api.lastError().contains(QStringLiteral("no longer available")));
    }

    void joinWithFriendsCode()
    {
        QSignalSpy created(&alice.api, &ApiClient::invitationCreated);
        alice.api.createInvitation();
        QTRY_COMPARE(created.size(), 1);
        QVERIFY2(bob.join(created.first().first().toString(), QStringLiteral("Bob")), qPrintable(bob.api.lastError()));
        QTRY_COMPARE(bob.api.friends().size(), 1);
        QCOMPARE(bob.api.friends().first().toMap().value(QStringLiteral("displayName")).toString(), QStringLiteral("Alice"));
        alice.api.loadFriends();
        QTRY_COMPARE(alice.api.friends().size(), 1);
        alice.api.loadInvitations();
        QTRY_VERIFY(alice.api.invitations().isEmpty());
    }

    void signOutAndBackIn()
    {
        const QString id = alice.api.accountId();
        alice.api.signOut();
        QVERIFY(!alice.api.signedIn() && alice.api.joined());
        alice.api.signIn(alice.api.baseUrl());
        QTRY_VERIFY2(alice.api.signedIn(), qPrintable(alice.api.lastError()));
        QCOMPARE(alice.api.accountId(), id);
        QTRY_COMPARE(alice.api.friends().size(), 1);

        ApiClient relaunched(alice.folder.path());
        relaunched.start();
        QTRY_VERIFY2(relaunched.signedIn(), qPrintable(relaunched.lastError()));
        QCOMPARE(relaunched.accountId(), id);
    }

    void cancelInvitation()
    {
        alice.api.createInvitation();
        QTRY_COMPARE(alice.api.invitations().size(), 1);
        alice.api.cancelInvitation(alice.api.invitations().first().toMap().value(QStringLiteral("id")).toString());
        QTRY_VERIFY(alice.api.invitations().isEmpty());
    }

    void exchangeAllContentTypes()
    {
        QImage picture(64, 48, QImage::Format_RGB32);
        picture.fill(QColor(Qt::darkCyan));
        const QString png = files.filePath(QStringLiteral("a picture.png"));
        const QString jpeg = files.filePath(QStringLiteral("photo.jpg"));
        const QString gif = files.filePath(QStringLiteral("loop.gif"));
        QVERIFY(picture.save(png) && picture.save(jpeg));
        QFile gifFile(gif);
        QVERIFY(gifFile.open(QIODevice::WriteOnly));
        gifFile.write(QByteArray::fromHex(
            "47494638396103000100800000233c37ff805e21ff0b4e45545343415045322e300301000000"
            "21f90400190000002c00000000030001000002030c411400"
            "21f90400190000002c000000000300010000020304431400"
            "21f90400190000002c000000000300010000020304c114003b"));
        gifFile.close();

        for (const auto& [from, to] : {std::pair<Person*, Person*>{&alice, &bob}, {&bob, &alice}}) {
            QVERIFY2(from->send(*to, QStringLiteral("Xin chào 👋")), qPrintable(from->api.lastError()));
            QVERIFY2(from->send(*to, QString(), QUrl::fromLocalFile(png).toString()), qPrintable(from->api.lastError()));
            QVERIFY2(from->send(*to, QStringLiteral("A photo"), jpeg), qPrintable(from->api.lastError()));
            QVERIFY2(from->send(*to, QStringLiteral("A loop"), gif), qPrintable(from->api.lastError()));
        }
        for (Person* person : {&alice, &bob}) {
            QVERIFY(person->refresh());
            QCOMPARE(person->board.count(), 4);
            QCOMPARE(person->sent.count(), 4);
            QCOMPARE(field(person->board, 3, "note"), QStringLiteral("Xin chào 👋"));
            QTRY_VERIFY(field(person->board, 0, "preview").startsWith(QStringLiteral("data:image/jpeg")));
            person->board.setSelected(0);
            QTRY_VERIFY(field(person->board, 0, "gif").startsWith(QStringLiteral("data:image/gif")));
            person->board.setSelected(2);
            QTRY_VERIFY(field(person->board, 2, "image").startsWith(QStringLiteral("data:image/png")));
            person->board.setSelected(-1);
        }
        QCOMPARE(field(bob.board, 0, "id"), field(alice.sent, 0, "id"));
        const QDateTime expiresAt = bob.board.posts().first().toMap().value(QStringLiteral("expiresAt")).toDateTime();
        const qint64 left = QDateTime::currentDateTimeUtc().secsTo(expiresAt);
        QVERIFY(left > 24 * 60 * 60 - 120 && left <= 24 * 60 * 60 + 5);
    }

    void largePhotoArrivesShrunk()
    {
        QImage photo(4000, 3000, QImage::Format_RGB32);
        photo.fill(QColor(Qt::darkGreen));
        const QString path = files.filePath(QStringLiteral("large.jpg"));
        QVERIFY(photo.save(path));
        QVERIFY2(alice.send(bob, QString(), path), qPrintable(alice.api.lastError()));
        QVERIFY(bob.refresh());
        QTRY_VERIFY(!field(bob.board, 0, "preview").isEmpty());
        const auto decode = [](const QString& dataUrl) {
            return QImage::fromData(QByteArray::fromBase64(dataUrl.section(QLatin1Char(','), 1).toLatin1()));
        };
        QCOMPARE(decode(field(bob.board, 0, "preview")).size(), QSize(480, 360));
        bob.board.setSelected(0);
        QTRY_VERIFY(!field(bob.board, 0, "image").isEmpty());
        QCOMPARE(decode(field(bob.board, 0, "image")).size(), QSize(2048, 1536));
        bob.board.setSelected(-1);
        // Leaves the counts as the next tests expect them.
        alice.sent.setSelected(0);
        alice.sent.retractSelected();
        QTRY_COMPARE(alice.sent.count(), 4);
        QVERIFY(bob.refresh());
    }

    void hideKeepsTheSendersCopy()
    {
        const QString id = field(bob.board, 3, "id");
        bob.board.setSelected(3);
        bob.board.hideSelected();
        QTRY_COMPARE(bob.board.count(), 3);
        QVERIFY(alice.refresh() && bob.refresh());
        QCOMPARE(bob.board.count(), 3);
        QCOMPARE(field(alice.sent, 3, "id"), id);
    }

    void retractRemovesBothCopies()
    {
        // Bob is looking at the post when Alice retracts it.
        alice.sent.setSelected(0);
        alice.sent.retractSelected();
        QTRY_COMPARE(alice.sent.count(), 3);
        bob.board.setSelected(0);
        QTRY_COMPARE(bob.board.count(), 2);
        QCOMPARE(bob.board.selected(), -1);
        QVERIFY(bob.refresh());
        QCOMPARE(bob.board.count(), 2);
    }

    void unfriendKeepsHistory()
    {
        bob.api.removeFriend(alice.api.accountId());
        QTRY_VERIFY(bob.api.friends().isEmpty());
        QVERIFY(!alice.send(bob, QStringLiteral("Too late")));
        QCOMPARE(alice.api.sendStatus(), QStringLiteral("failed"));
        QVERIFY(alice.refresh());
        QCOMPARE(alice.sent.count(), 3);
        QVERIFY(connectFriends());
        QVERIFY(alice.send(bob, QStringLiteral("Friends again")));
    }

    void blockHidesHistoryUntilUnblocked()
    {
        bob.api.blockAccount(alice.api.accountId());
        QTRY_COMPARE(bob.api.blocks().size(), 1);
        QTRY_COMPARE(bob.board.count(), 0);
        QVERIFY(alice.refresh());
        QCOMPARE(alice.board.count() + alice.sent.count(), 0);
        QVERIFY(!alice.send(bob, QStringLiteral("Blocked")));

        bob.api.unblockAccount(alice.api.accountId());
        QTRY_VERIFY(bob.api.blocks().isEmpty());
        QTRY_COMPARE(bob.board.count(), 3);
        QVERIFY(bob.api.friends().isEmpty());
        QVERIFY(alice.refresh());
        QCOMPARE(alice.sent.count(), 4);
    }

    void deleteAccountRemovesPosts()
    {
        QSignalSpy deleted(&alice.api, &ApiClient::accountDeleted);
        alice.api.deleteAccount();
        QTRY_COMPARE(deleted.size(), 1);
        QVERIFY(bob.refresh());
        QCOMPARE(bob.board.count() + bob.sent.count(), 0);

        // The key is gone from the device, so signing in is no longer possible.
        QVERIFY(!alice.api.joined());
        alice.api.signIn(qEnvironmentVariable("CB_E2E_URL"));
        QTRY_VERIFY(!alice.api.lastError().isEmpty());
        QVERIFY(!alice.api.signedIn());
    }
};

QTEST_GUILESS_MAIN(TwoAccountsTest)
#include "two_accounts.moc"
