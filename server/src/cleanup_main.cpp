#include "cleanup.h"
#include "database.h"
#include "media.h"

#include <QCoreApplication>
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
    const QString mediaRoot = environmentValue("CB_MEDIA_ROOT");
    if (databaseUrl.isEmpty() || mediaRoot.isEmpty()) {
        qCritical("Missing required cleanup configuration.");
        return 1;
    }

    QString error;
    PgConnection connection = PgConnection::open(databaseUrl, &error);
    if (!connection.isOpen()) {
        qCritical("Unable to open database connection for cleanup.");
        return 1;
    }

    MediaStorage storage(mediaRoot);
    CleanupSummary summary;
    const bool orphans = application.arguments().contains(QStringLiteral("--orphans"));
    if (!runCleanup(connection, storage, &summary, &error)
        || (orphans && !removeOrphanFiles(connection, storage, &summary, &error))) {
        qCritical("Cleanup failed: %s", error.toUtf8().constData());
        return 1;
    }
    qInfo("Cleanup completed: %d expired posts, %d unused accounts, %d purge jobs, %d orphan files",
          summary.postsExpired, summary.accountsRemoved, summary.jobsCompleted, summary.orphanFilesRemoved);
    return 0;
}
