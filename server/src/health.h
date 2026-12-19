#pragma once

#include "database.h"

#include <QString>
#include <QtGlobal>
#include <memory>
#include <vector>

// One thing that must be true for the server to work. To check something new, derive a class and
// list it in defaultHealthChecks().
class HealthCheck {
public:
    virtual ~HealthCheck() = default;
    virtual bool passes(PgConnection& connection) const = 0;
};

// Posts are deleted at 24 hours, so a much older one means cleanup has stopped.
class CleanupRuns final : public HealthCheck {
public:
    bool passes(PgConnection& connection) const override;
};

class DiskHasSpace final : public HealthCheck {
public:
    DiskHasSpace(QString folder, qint64 neededBytes);
    bool passes(PgConnection& connection) const override;

private:
    QString folder_;
    qint64 neededBytes_;
};

using HealthChecks = std::vector<std::unique_ptr<HealthCheck>>;
HealthChecks defaultHealthChecks(const QString& mediaRoot);

// Also false when the database does not answer.
bool isHealthy(const QString& databaseUrl, const HealthChecks& checks);
