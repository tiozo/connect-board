#include "ApiClient.h"
#include "BoardModel.h"
#include "fake_api_server.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

class ShellTest : public QObject {
    Q_OBJECT
public:
    QQuickWindow *window = nullptr;
    ApiClient *api = nullptr;
    BoardModel *board = nullptr;
    BoardModel *sentBoard = nullptr;

private:
    FakeApiServer server;

    // Repeater and dialog items are only reachable through the visual tree.
    static QQuickItem *search(QQuickItem *parent, const QString &name)
    {
        if (parent->objectName() == name)
            return parent;
        for (QQuickItem *child : parent->childItems()) {
            if (QQuickItem *found = search(child, name))
                return found;
        }
        return nullptr;
    }
    QQuickItem *item(const char *name) { return search(window->contentItem(), QString::fromLatin1(name)); }
    bool shown(const char *name)
    {
        QQuickItem *found = item(name);
        return found && found->isVisible();
    }
    void click(QQuickItem *target, QPointF position)
    {
        QTest::mouseClick(window, Qt::LeftButton, {}, target->mapToScene(position).toPoint());
    }
    bool click(const char *name)
    {
        if (!QTest::qWaitFor([&]() { return shown(name) && item(name)->isEnabled(); }))
            return false;
        click(item(name), item(name)->boundingRect().center());
        return true;
    }
    QString screen() const { return window->property("screen").toString(); }
    void swipe(int from, int to)
    {
        QTest::mousePress(window, Qt::LeftButton, {}, {from, 300});
        for (int step = 1; step <= 10; ++step)
            QTest::mouseMove(window, {from + (to - from) * step / 10, 300}, 10);
        QTest::mouseRelease(window, Qt::LeftButton, {}, {to, 300}, 10);
    }

private slots:
    void playback()
    {
        QVERIFY(window && QTest::qWaitForWindowActive(window));
        auto grid = item("grid");
        auto gif = item("gif");
        auto toggle = item("playback");
        auto back = item("back");
        QVERIFY(grid && gif && toggle && back);
        QCOMPARE(grid->property("count").toInt(), 4);
        QVERIFY(!gif->isVisible());
        click(grid, {60, 60});
        QTRY_VERIFY(gif->isVisible());
        QTRY_COMPARE(gif->property("frameCount").toInt(), 3);
        QTRY_VERIFY(gif->property("currentFrame").toInt() > 0);
        QTRY_VERIFY(toggle->isVisible());
        click(toggle, toggle->boundingRect().center());
        QVERIFY(gif->property("paused").toBool());
        const auto frame = gif->property("currentFrame");
        QTest::qWait(400);
        QCOMPARE(gif->property("currentFrame"), frame);
        click(toggle, toggle->boundingRect().center());
        QTRY_VERIFY(gif->property("currentFrame") != frame);
        click(back, back->boundingRect().center());
        QVERIFY(grid->isVisible());
        QVERIFY(gif->property("source").toUrl().isEmpty());
        click(grid, {60, 60});
        QTRY_VERIFY(toggle->isVisible());
        click(toggle, toggle->boundingRect().center());
        QVERIFY(gif->property("paused").toBool());
        QVERIFY(!window->close());
        QVERIFY(window->isVisible() && grid->isVisible());
        QVERIFY(gif->property("source").toUrl().isEmpty());
        click(grid, {60, 60});
        QTRY_VERIFY(gif->isVisible() && !gif->property("paused").toBool());
        const auto reopenedFrame = gif->property("currentFrame");
        QTRY_VERIFY(gif->property("currentFrame") != reopenedFrame);
        click(back, back->boundingRect().center());
        click(grid, {grid->property("cellWidth").toDouble() + 60, 60});
        QVERIFY(!grid->isVisible() && !gif->isVisible());
        QVERIFY(click("back"));
    }

    void signInAndNavigate()
    {
        server.seed(30, 2, true);
        QVERIFY(server.listen());
        QVERIFY(!shown("nav-board"));
        QVERIFY(click("accountButton"));
        QCOMPARE(screen(), QStringLiteral("account"));
        item("server")->setProperty("text", server.url());
        QVERIFY(!item("connect")->isEnabled() && !shown("useCode"));
        // A link brings its own server address; a plain code needs one.
        QVERIFY(!shown("server"));
        item("joinCode")->setProperty("text", QStringLiteral("BAD"));
        item("nickname")->setProperty("text", QStringLiteral("Alice"));
        QVERIFY(shown("server"));
        QVERIFY(click("connect"));
        QTRY_VERIFY(item("accountError")->property("text").toString().contains(QStringLiteral("no longer available")));
        QCOMPARE(item("nickname")->property("text").toString(), QStringLiteral("Alice"));
        item("server")->setProperty("text", QStringLiteral("http://wrong.invalid"));
        item("joinCode")->setProperty("text", QString(QStringLiteral("Join me! ") + server.url() + QStringLiteral("/join#GOOD-CODE")));
        QVERIFY(!shown("server"));
        QVERIFY(click("connect"));
        QTRY_COMPARE(item("grid")->property("count").toInt(), 24);
        QCOMPARE(screen(), QStringLiteral("board"));
        QVERIFY(item("joinCode")->property("text").toString().isEmpty());

        for (const char *name : {"sent", "compose", "friends", "account"}) {
            QVERIFY(click((QByteArray("nav-") + name).constData()));
            QCOMPARE(screen(), QString::fromLatin1(name));
            // Closing a secondary screen goes back instead of quitting.
            QVERIFY(!window->close());
            QCOMPARE(screen(), QStringLiteral("board"));
        }
    }

    void scrollPositionSurvivesUpdates()
    {
        auto grid = item("grid");
        QTRY_VERIFY(!board->posts().at(23).toMap().value(QStringLiteral("preview")).toString().isEmpty());
        grid->setProperty("contentY", 300);
        // Opening a post replaces its row several times as detail and media arrive.
        click(grid, {60, 60});
        QTRY_VERIFY(board->selected() > 0);
        QTRY_VERIFY(!board->current().value(QStringLiteral("image")).toString().isEmpty());
        QVERIFY(click("back"));
        QCOMPARE(grid->property("contentY").toReal(), 300.0);
        board->refresh();
        QTRY_VERIFY(!board->loading());
        QCOMPARE(grid->property("contentY").toReal(), 300.0);
    }

    void swipeAndZoom()
    {
        board->setSelected(0);
        QTRY_VERIFY(shown("still") && shown("zoom"));
        swipe(330, 60);
        QTRY_COMPARE(board->selected(), 1);
        swipe(60, 330);
        QTRY_COMPARE(board->selected(), 0);
        QTRY_VERIFY(shown("zoom"));
        QVERIFY(click("zoom"));
        QCOMPARE(item("still")->scale(), 2.5);
        swipe(330, 60);
        QCOMPARE(board->selected(), 0);
        QVERIFY(click("next"));
        QTRY_COMPARE(item("still")->scale(), 1.0);
        QVERIFY(click("back"));
    }

    void retractAsksFirst()
    {
        QVERIFY(click("nav-sent"));
        click(item("sentGrid"), {60, 60});
        QTRY_COMPARE(sentBoard->selected(), 0);
        QVERIFY(click("postAction"));
        QVERIFY(click("confirmCancel"));
        QTRY_VERIFY(!shown("confirmAccept"));
        QVERIFY(!server.find(QStringLiteral("sent-1"))->retracted);
        QVERIFY(click("postAction"));
        QVERIFY(click("confirmAccept"));
        QTRY_COMPARE(sentBoard->count(), 1);
        QVERIFY(server.find(QStringLiteral("sent-1"))->retracted);
        QTRY_VERIFY(!shown("confirmAccept"));
        QCOMPARE(board->count(), 24);
    }

    void acceptNeedsPreview()
    {
        QVERIFY(click("nav-friends"));
        QVERIFY(!shown("acceptInvitation"));
        item("inviteCode")->setProperty("text", QStringLiteral("BAD"));
        QVERIFY(click("previewInvitation"));
        QTRY_VERIFY(item("inviteMessage")->property("text").toString().contains(QStringLiteral("no longer available")));
        QVERIFY(!shown("acceptInvitation"));
        item("inviteCode")->setProperty("text", QStringLiteral("https://elsewhere.test/join#GOOD-CODE"));
        QVERIFY(click("previewInvitation"));
        QVERIFY(item("inviteMessage")->property("text").toString().contains(QStringLiteral("https://elsewhere.test")));
        item("inviteCode")->setProperty("text", QString(server.url() + QStringLiteral("/join#GOOD-CODE")));
        QVERIFY(click("previewInvitation"));
        QTRY_VERIFY(shown("acceptInvitation"));
        QVERIFY(item("inviteMessage")->property("text").toString().contains(QStringLiteral("Bob")));
        item("inviteCode")->setProperty("text", QStringLiteral("OTHER"));
        QVERIFY(!shown("acceptInvitation"));
    }

    void shareInvite()
    {
        api->createInvitation();
        QTRY_VERIFY(shown("copyInvite"));
        QVERIFY(click("copyInvite"));
        QCOMPARE(QGuiApplication::clipboard()->text(), QString(server.url() + QStringLiteral("/join#CB-NEW")));
        QVERIFY(!shown("inviteQr"));
        QVERIFY(click("toggleQr"));
        QTRY_VERIFY(shown("inviteQr") && item("inviteQr")->property("status").toInt() == 1);
    }

    void composeClearsDraftAfterSending()
    {
        QVERIFY(click("nav-compose"));
        // The only friend is chosen automatically.
        QCOMPARE(item("recipient")->property("displayText").toString(), QStringLiteral("To Bob"));
        QVERIFY(!item("sendPost")->isEnabled());
        item("note")->setProperty("text", QStringLiteral("Hello"));
        server.dropSendResponses = true;
        QVERIFY(click("sendPost"));
        QTRY_VERIFY(shown("retryPost"));
        QCOMPARE(item("note")->property("text").toString(), QStringLiteral("Hello"));
        server.dropSendResponses = false;
        QVERIFY(click("retryPost"));
        QTRY_COMPARE(item("sendResult")->property("text").toString(), QStringLiteral("Delivered"));
        QVERIFY(item("note")->property("text").toString().isEmpty());
        item("note")->setProperty("text", QStringLiteral("Private draft"));
        QVERIFY(!shown("sendResult"));
    }

    void composeWithPicture()
    {
        QTemporaryDir directory;
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QFile file(directory.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                ? QUrl::fromLocalFile(file.fileName()).toString() : QString();
        };
        auto compose = item("composeScreen");
        item("note")->setProperty("text", QString());

        // The picker itself opens; choosing a file calls attach() with its URL.
        QVERIFY(click("pickAttachment"));
        auto picker = window->findChild<QObject *>("picturePicker");
        QVERIFY(picker);
        QTRY_VERIFY(picker->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_VERIFY(!picker->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(compose, "attach", Q_ARG(QVariant, write("notes.png", "not a picture"))));
        QVERIFY(shown("attachmentError") && !item("sendPost")->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(compose, "attach", Q_ARG(QVariant, write("my picture.png", FakeApiServer::png()))));
        QVERIFY(!shown("attachmentError"));
        QTRY_VERIFY(shown("attachmentPreview") && item("attachmentPreview")->property("status").toInt() == 1);
        QVERIFY(click("sendPost"));
        QTRY_COMPARE(item("sendResult")->property("text").toString(), QStringLiteral("Delivered"));
        QVERIFY(!shown("attachmentPreview"));
        QVERIFY(server.posts.first().sentByAlice && server.posts.first().picture);
        item("note")->setProperty("text", QStringLiteral("Private draft"));
    }

    void signOutAndBackIn()
    {
        QVERIFY(click("nav-account"));
        QVERIFY(click("signOut"));
        QTRY_COMPARE(screen(), QStringLiteral("account"));
        QVERIFY(!shown("nav-board") && !shown("joinCode") && !shown("nickname"));
        QVERIFY(item("note")->property("text").toString().isEmpty());
        QVERIFY(click("useCode"));
        QVERIFY(shown("joinCode"));
        QVERIFY(click("useCode"));
        QVERIFY(click("connect"));
        QTRY_COMPARE(screen(), QStringLiteral("board"));
    }

    void forgottenDeviceReturnsToJoin()
    {
        item("note")->setProperty("text", QStringLiteral("Private draft"));
        server.expireSession();
        server.joined = false;
        board->refresh();
        QTRY_COMPARE(screen(), QStringLiteral("account"));
        QVERIFY(shown("connect") && shown("joinCode") && !shown("nav-board"));
        QTRY_VERIFY(item("accountError")->property("text").toString().contains(QStringLiteral("no longer has an account")));
        QVERIFY(item("note")->property("text").toString().isEmpty());
    }
};

int smokeTest(QObject *root, ApiClient *api, BoardModel *board, BoardModel *sentBoard)
{
    ShellTest test;
    test.window = qobject_cast<QQuickWindow *>(root);
    test.api = api;
    test.board = board;
    test.sentBoard = sentBoard;
    return QTest::qExec(&test);
}

#include "smoke.moc"
