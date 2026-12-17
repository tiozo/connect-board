#include "database.h"

#include <QCoreApplication>
#include <QFile>
#include <QString>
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
    const QString migrationPath = argc > 1
        ? QString::fromLocal8Bit(argv[1])
        : environmentValue("CB_MIGRATION_FILE");
    if (databaseUrl.isEmpty() || migrationPath.isEmpty()) {
        qCritical("Missing required migration configuration.");
        return 1;
    }

    QFile file(migrationPath);
    if (!file.open(QIODevice::ReadOnly)) {
        qCritical("Unable to read migration file.");
        return 1;
    }
    const QByteArray sql = file.readAll();
    file.close();

    QString error;
    PgConnection connection = PgConnection::open(databaseUrl, &error);
    if (!connection.isOpen()) {
        qCritical("Unable to open database connection for migration.");
        return 1;
    }
    PgResult result = connection.exec(sql);
    if (!result.ok()) {
        qCritical("Migration failed.");
        return 1;
    }
    qInfo("Migration applied.");
    return 0;
}
