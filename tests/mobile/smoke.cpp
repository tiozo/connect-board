#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

class ShellTest : public QObject {
    Q_OBJECT
public:
    QQuickWindow *window = nullptr;

private slots:
    void playback()
    {
        QVERIFY(window && QTest::qWaitForWindowActive(window));
        auto grid = window->findChild<QQuickItem *>("grid");
        auto gif = window->findChild<QQuickItem *>("gif");
        auto toggle = window->findChild<QQuickItem *>("playback");
        auto back = window->findChild<QQuickItem *>("back");
        QVERIFY(grid && gif && toggle && back);
        QCOMPARE(grid->property("count").toInt(), 4);
        QVERIFY(!gif->isVisible());
        auto click = [this](QQuickItem *item, QPointF position) {
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(position).toPoint());
        };
        click(grid, {60, 60});
        QTRY_VERIFY(gif->isVisible());
        QTRY_COMPARE(gif->property("frameCount").toInt(), 3);
        QTRY_VERIFY(gif->property("currentFrame").toInt() > 0);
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
    }
};

int smokeTest(QObject *root)
{
    ShellTest test;
    test.window = qobject_cast<QQuickWindow *>(root);
    return QTest::qExec(&test);
}

#include "smoke.moc"
