#include "ApiClient.h"
#include "BoardModel.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QStringList>

#ifdef BOARD_SMOKE_TEST
int smokeTest(QObject *root);
int captureDemo(QObject *root, ApiClient *api, BoardModel *board, const QString &outputDir);
#endif

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    ApiClient api;
    BoardModel board(&api);
    QQmlApplicationEngine engine;
    engine.setInitialProperties({{"board", QVariant::fromValue(&board)}});
    engine.loadFromModule("ConnectBoard", "Board");
    if (engine.rootObjects().isEmpty())
        return 1;
#ifdef BOARD_SMOKE_TEST
    const QStringList arguments = app.arguments();
    if (arguments.contains("--smoke"))
        return smokeTest(engine.rootObjects().first());
    const int captureIndex = arguments.indexOf("--capture-demo");
    if (captureIndex >= 0) {
        if (captureIndex + 1 >= arguments.size())
            return 2;
        return captureDemo(engine.rootObjects().first(), &api, &board, arguments.at(captureIndex + 1));
    }
#endif
    return app.exec();
}
