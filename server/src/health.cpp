#include "health.h"

#include <QStorageInfo>

#include <algorithm>
#include <utility>

bool CleanupRuns::passes(PgConnection& connection) const {
    PgResult late = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM posts WHERE created_at <= now() - interval '25 hours' LIMIT 1"));
    return late.ok() && late.rows() == 0;
}

DiskHasSpace::DiskHasSpace(QString folder, qint64 neededBytes)
    : folder_(std::move(folder))
    , neededBytes_(neededBytes) {}

bool DiskHasSpace::passes(PgConnection&) const {
    return QStorageInfo(folder_).bytesAvailable() >= neededBytes_;
}

HealthChecks defaultHealthChecks(const QString& mediaRoot) {
    HealthChecks checks;
    checks.push_back(std::make_unique<CleanupRuns>());
    checks.push_back(std::make_unique<DiskHasSpace>(mediaRoot, qint64(2) * 1024 * 1024 * 1024));
    return checks;
}

bool isHealthy(const QString& databaseUrl, const HealthChecks& checks) {
    PgConnection connection = PgConnection::open(databaseUrl);
    return connection.isOpen()
        && std::all_of(checks.begin(), checks.end(), [&](const auto& check) { return check->passes(connection); });
}
