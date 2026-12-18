#include "ApiClient.h"
#include "BoardModel.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>

#ifdef BOARD_SMOKE_TEST
int smokeTest(QObject *root, ApiClient *api, BoardModel *board, BoardModel *sentBoard);
int captureDemo(QObject *root, ApiClient *api, BoardModel *board, BoardModel *sentBoard, const QString &outputDir);
#endif

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationName("ConnectBoard");
    QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#ifdef BOARD_SMOKE_TEST
    // Tests start as a new device every time.
    const QTemporaryDir testFolder;
    folder = testFolder.path();
#endif
    ApiClient api(folder);
    BoardModel board(&api);
    BoardModel sentBoard(&api, BoardModel::Feed::Sent);
    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {"board", QVariant::fromValue(&board)},
        {"sentBoard", QVariant::fromValue(&sentBoard)},
        {"defaultServer", QStringLiteral(CB_DEFAULT_SERVER)}});
    engine.loadFromModule("ConnectBoard", "Board");
    if (engine.rootObjects().isEmpty())
        return 1;
#ifdef BOARD_SMOKE_TEST
    const QStringList arguments = app.arguments();
    if (arguments.contains("--smoke"))
        return smokeTest(engine.rootObjects().first(), &api, &board, &sentBoard);
    const int captureIndex = arguments.indexOf("--capture-demo");
    if (captureIndex >= 0) {
        if (captureIndex + 1 >= arguments.size())
            return 2;
        return captureDemo(engine.rootObjects().first(), &api, &board, &sentBoard, arguments.at(captureIndex + 1));
    }
#endif
    api.start();
    return app.exec();
}
