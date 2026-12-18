#include "database.h"
#include "relationships.h"

#include <QCoreApplication>
#include <QString>
#include <cstdio>

// Prints a single-use invite code, valid for 24 hours, so the first person can join.
int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);

    QString databaseUrl = qEnvironmentVariable("CB_DATABASE_URL");
    if (databaseUrl.isEmpty()) {
        databaseUrl = qEnvironmentVariable("DATABASE_URL");
    }
    if (databaseUrl.isEmpty()) {
        qCritical("Missing required invite configuration.");
        return 1;
    }
    PgConnection connection = PgConnection::open(databaseUrl);
    if (!connection.isOpen()) {
        qCritical("Unable to open database connection.");
        return 1;
    }
    const QString code = createServerInvitation(connection);
    if (code.isEmpty()) {
        qCritical("Unable to create an invite code.");
        return 1;
    }
    std::printf("%s\n", qPrintable(code));
    return 0;
}
