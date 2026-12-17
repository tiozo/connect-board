#include "ApiClient.h"
#include "BoardModel.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QStringList>

#ifdef BOARD_SMOKE_TEST
int smokeTest(QObject *root, ApiClient *api, BoardModel *board, BoardModel *sentBoard);
int captureDemo(QObject *root, ApiClient *api, BoardModel *board, BoardModel *sentBoard, const QString &outputDir);
#endif

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ApiClient api;
    BoardModel board(&api);
    BoardModel sentBoard(&api, BoardModel::Feed::Sent);
    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {"board", QVariant::fromValue(&board)},
        {"sentBoard", QVariant::fromValue(&sentBoard)}});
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
#ifdef CB_DEV_LOGIN
    if (qEnvironmentVariableIsSet("CB_DEV_TOKEN"))
        api.signIn(qEnvironmentVariable("CB_DEV_SERVER"), qEnvironmentVariable("CB_DEV_TOKEN"));
#endif
    return app.exec();
}
