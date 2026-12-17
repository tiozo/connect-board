#include "api.h"

#include <QCoreApplication>
#include <QFile>
#include <QHostAddress>
#include <QString>
#include <QTcpServer>
#include <cstdlib>

namespace {

QString environmentValue(const char* name) {
    const char* value = std::getenv(name);
    return value ? QString::fromUtf8(value) : QString();
}

}

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);

    QString databaseUrl = environmentValue("CB_DATABASE_URL");
    if (databaseUrl.isEmpty()) {
        databaseUrl = environmentValue("DATABASE_URL");
    }
    const QString issuer = environmentValue("CB_AUTH_ISSUER");
    const QString audience = environmentValue("CB_AUTH_AUDIENCE");
    const QByteArray cursorSecret = environmentValue("CB_CURSOR_SECRET").toUtf8();
    const QString mediaRoot = environmentValue("CB_MEDIA_ROOT");

    QByteArray publicKeyPem = environmentValue("CB_AUTH_PUBLIC_KEY_PEM").toUtf8();
    if (publicKeyPem.isEmpty()) {
        const QString keyFile = environmentValue("CB_AUTH_PUBLIC_KEY_FILE");
        if (!keyFile.isEmpty()) {
            QFile file(keyFile);
            if (!file.open(QIODevice::ReadOnly)) {
                qCritical("Unable to read authentication public key file.");
                return 1;
            }
            publicKeyPem = file.readAll();
        }
    }

    if (databaseUrl.isEmpty() || issuer.isEmpty() || audience.isEmpty() || publicKeyPem.isEmpty() || cursorSecret.isEmpty() || mediaRoot.isEmpty()) {
        qCritical("Missing required server configuration.");
        return 1;
    }

    AuthConfig authConfig;
    authConfig.issuer = issuer;
    authConfig.audience = audience;
    authConfig.publicKeyPem = publicKeyPem;

    SendLimits limits;
    bool postLimitOk = true;
    bool mediaLimitOk = true;
    const QString postLimit = environmentValue("CB_DAILY_POST_LIMIT");
    const QString mediaLimit = environmentValue("CB_DAILY_MEDIA_BYTES");
    if (!postLimit.isEmpty()) {
        limits.posts = postLimit.toInt(&postLimitOk);
    }
    if (!mediaLimit.isEmpty()) {
        limits.mediaBytes = mediaLimit.toLongLong(&mediaLimitOk);
    }
    if (!postLimitOk || !mediaLimitOk || limits.posts < 1 || limits.mediaBytes < 1) {
        qCritical("Invalid sending limit.");
        return 1;
    }

    Api api(databaseUrl, authConfig, cursorSecret, mediaRoot, limits);
    QString validationError;
    if (!api.validate(&validationError)) {
        qCritical("Invalid authentication configuration: %s", validationError.toUtf8().constData());
        return 1;
    }

    QHostAddress listenAddress;
    const QString host = environmentValue("CB_LISTEN_HOST").isEmpty()
        ? QStringLiteral("127.0.0.1")
        : environmentValue("CB_LISTEN_HOST");
    if (host == QStringLiteral("0.0.0.0")) {
        listenAddress = QHostAddress::AnyIPv4;
    } else if (!listenAddress.setAddress(host)) {
        qCritical("Invalid listen host.");
        return 1;
    }

    bool portOk = false;
    const QString portText = environmentValue("CB_LISTEN_PORT").isEmpty()
        ? QStringLiteral("8080")
        : environmentValue("CB_LISTEN_PORT");
    const int portNumber = portText.toInt(&portOk);
    if (!portOk || portNumber < 0 || portNumber > 65535) {
        qCritical("Invalid listen port.");
        return 1;
    }

    QHttpServer server;
    if (!api.registerRoutes(server)) {
        qCritical("Unable to register HTTP routes.");
        return 1;
    }
    auto* tcpServer = new QTcpServer();
    if (!tcpServer->listen(listenAddress, static_cast<quint16>(portNumber)) || !server.bind(tcpServer)) {
        delete tcpServer;
        qCritical("Unable to listen for HTTP requests.");
        return 1;
    }
    qInfo("Connect Board API listening on port %u", static_cast<unsigned int>(tcpServer->serverPort()));
    return application.exec();
}
