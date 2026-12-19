#include "database.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QString>

// Applies the database files that were not applied before, in name order. Running it again is safe.
int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);

    QString databaseUrl = qEnvironmentVariable("CB_DATABASE_URL");
    if (databaseUrl.isEmpty()) {
        databaseUrl = qEnvironmentVariable("DATABASE_URL");
    }
    const QDir folder(argc > 1 ? QString::fromLocal8Bit(argv[1]) : qEnvironmentVariable("CB_MIGRATIONS"));
    const QStringList files = folder.entryList({QStringLiteral("*.sql")}, QDir::Files, QDir::Name);
    if (databaseUrl.isEmpty() || files.isEmpty()) {
        qCritical("Missing required migration configuration.");
        return 1;
    }

    PgConnection connection = PgConnection::open(databaseUrl);
    if (!connection.isOpen()) {
        qCritical("Unable to open database connection for migration.");
        return 1;
    }
    // The lock makes a second run wait. It ends with the connection.
    if (!connection.exec(QByteArrayLiteral("SELECT pg_advisory_lock(4207849)")).ok()
        || !connection.exec(QByteArrayLiteral("SET client_min_messages = warning")).ok()
        || !connection.exec(QByteArrayLiteral("CREATE TABLE IF NOT EXISTS schema_migrations ("
                                              "name text PRIMARY KEY, applied_at timestamptz NOT NULL DEFAULT now())")).ok()) {
        qCritical("Unable to prepare the migration list.");
        return 1;
    }

    for (const QString& name : files) {
        PgResult known = connection.execParams(
            QByteArrayLiteral("SELECT 1 FROM schema_migrations WHERE name = $1"), {name.toUtf8()});
        if (!known.ok()) {
            qCritical("Unable to read the migration list.");
            return 1;
        }
        if (known.rows() == 1) {
            continue;
        }
        QFile file(folder.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) {
            qCritical("Unable to read %s.", qPrintable(name));
            return 1;
        }
        // Recorded together with its changes, so a file never counts as applied when it was not.
        PgTransaction transaction(connection);
        const PgResult applied = connection.exec(file.readAll());
        if (!transaction.ok() || !applied.ok()
            || !connection.execParams(QByteArrayLiteral("INSERT INTO schema_migrations (name) VALUES ($1)"), {name.toUtf8()}).ok()
            || !transaction.commit()) {
            qCritical("Migration %s failed: %s", qPrintable(name), qPrintable(applied.errorMessage().trimmed()));
            return 1;
        }
        qInfo("Applied %s.", qPrintable(name));
    }
    qInfo("The database is up to date.");
    return 0;
}
